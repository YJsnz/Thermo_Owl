#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim_core.h"

static char file_data[32768];
typedef struct { unsigned id, task, release, deadline, start, finish, exec, budget, missed, overrun; } sim_csv_row_t;
static sim_result_t g_result;
static sim_csv_row_t g_rows[SIM_MAX_EVENTS];
static int number(const char *s, const char *key, unsigned *v)
{
    char pat[64]; char *p;
    (void)snprintf(pat, sizeof(pat), "\"%s\"", key); p = strstr(s, pat);
    if (!p || !(p = strchr(p, ':'))) return 0;
    *v = (unsigned)strtoul(p + 1, NULL, 10); return 1;
}
static int load_config(const char *path, sim_config_t *cfg, ads_task_param_t *tasks)
{
    FILE *f = fopen(path, "rb"); char *p; int n = 0;
    if (!f) return 0;
    size_t got = fread(file_data, 1u, sizeof(file_data)-1u, f); fclose(f); file_data[got] = 0;
    if (!number(file_data,"duration_ms",&cfg->duration_ms) || !number(file_data,"quantum_ms",&cfg->quantum_ms) ||
        !number(file_data,"feedback_window_ms",&cfg->feedback_window_ms) || !number(file_data,"seed",&cfg->seed)) return 0;
    p = strstr(file_data,"\"tasks\""); if (!p) return 0;
    while ((p = strchr(p, '{')) != NULL) {
        char *end = strchr(p, '}'); unsigned id,period,deadline,budget,prio;
        if (!end) break;
        char save = end[1]; end[1] = 0;
        if (number(p,"task_id",&id)) {
            if (n >= (int)SCHED_MAX_TASKS || !number(p,"period_ms",&period) || !number(p,"deadline_ms",&deadline) ||
                !number(p,"budget_ms",&budget) || !number(p,"prio",&prio)) { end[1]=save; return 0; }
            tasks[n].task_id=(uint16_t)id; tasks[n].period_ms=period; tasks[n].deadline_ms=deadline;
            tasks[n].budget_ms=budget; tasks[n].priority=(int)prio;
            tasks[n].criticality = strstr(p,"\"criticality\": \"high\"") ? CRIT_HIGH :
                (strstr(p,"\"criticality\": \"low\"") ? CRIT_LOW : CRIT_MID);
            n++;
        }
        end[1]=save; p=end+1;
        if (*p == ']') break;
    }
    cfg->tasks=tasks; cfg->task_count=n; cfg->params=NULL; return n > 0;
}
static const char *policy_name(sched_policy_t p) { return p==SCHED_FIFO?"fifo":p==SCHED_FIXED_PRIO?"fp":p==SCHED_EDF?"edf":"ads"; }
int main(int argc, char **argv)
{
    sim_config_t cfg; ads_task_param_t tasks[SCHED_MAX_TASKS]; sim_result_t *r;
    sched_policy_t policy; const char *path, *csv; FILE *f; size_t i; sim_csv_row_t *rows;
    if (argc != 4) { fprintf(stderr,"usage: sim_main <fifo|fp|edf|ads> <config.json> <output.csv>\n"); return 2; }
    policy = !strcmp(argv[1],"fifo")?SCHED_FIFO:!strcmp(argv[1],"fp")?SCHED_FIXED_PRIO:!strcmp(argv[1],"edf")?SCHED_EDF:!strcmp(argv[1],"ads")?SCHED_ADS:(sched_policy_t)-1;
    if ((int)policy < 0) { fprintf(stderr,"invalid policy\n"); return 2; }
    path=argv[2]; csv=argv[3]; memset(&cfg,0,sizeof(cfg));
    if (!load_config(path,&cfg,tasks)) { fprintf(stderr,"invalid or unsupported config: %s\n",path); return 2; }
    r=&g_result; memset(r,0,sizeof(*r)); rows=g_rows; memset(rows,0,sizeof(g_rows));
    if(sim_run(policy,&cfg,r)!=OWL_OK) return 4;
    for(i=0;i<r->event_count;i++) if(r->events[i].event==LOG_EVT_RELEASE) {
        sim_csv_row_t *q=&rows[r->events[i].job_id]; q->id=r->events[i].job_id; q->task=r->events[i].task_id; q->release=r->events[i].time_ms;
        q->deadline=r->events[i].deadline_ms; q->budget=r->events[i].budget_ms;
    } else if(r->events[i].job_id<=r->jobs) {
        sim_csv_row_t *q=&rows[r->events[i].job_id];
        if(r->events[i].event==LOG_EVT_START && q->start==0u) q->start=r->events[i].time_ms;
        if(r->events[i].event==LOG_EVT_COMPLETE || r->events[i].event==LOG_EVT_MISS || r->events[i].event==LOG_EVT_OVERRUN) {
            q->finish=r->events[i].time_ms; q->exec=r->events[i].exec_ms;
            if(r->events[i].event!=LOG_EVT_COMPLETE) q->missed=1u;
            if(r->events[i].event==LOG_EVT_OVERRUN) q->overrun=1u;
        }
    }
    f=fopen(csv,"wb"); if(!f) return 5;
    fprintf(f,"job_id,task_id,policy,release_ms,deadline_ms,start_ms,finish_ms,exec_ms,budget_ms,wait_ms,response_ms,missed,overrun\n");
    for(i=1;i<=r->jobs;i++) if(rows[i].id) {
        sim_csv_row_t *q=&rows[i];
        fprintf(f,"%u,%u,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",q->id,q->task,policy_name(policy),q->release,q->deadline,q->start,q->finish,q->exec,q->budget,q->start>=q->release?q->start-q->release:0u,q->finish>=q->release?q->finish-q->release:0u,q->missed,q->overrun);
    }
    fclose(f);
    {
        char meta_path[1024]; FILE *mf;
        if (snprintf(meta_path,sizeof(meta_path),"%s.metrics.csv",csv) >= (int)sizeof(meta_path)) return 6;
        mf=fopen(meta_path,"wb"); if(!mf)return 5;
        fprintf(mf,"duration_ms,context_switches,preempts\n%u,%u,%u\n",cfg.duration_ms,r->context_switches,r->preempts);
        fclose(mf);
    }
    printf("policy=%s duration_ms=%u jobs=%u completions=%u misses=%u overruns=%u preempts=%u context_switches=%u cpu_utilization=%.6f events=%u\n",
        policy_name(policy),r->now_ms,r->jobs,r->completions,r->misses,r->overruns,r->preempts,r->context_switches,
        (double)r->executed_ms/(double)cfg.duration_ms,(unsigned)r->event_count);
    return 0;
}
