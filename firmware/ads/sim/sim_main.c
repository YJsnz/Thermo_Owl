#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim_core.h"

static char file_data[32768];
static sim_result_t g_result;
static int number(const char *s, const char *key, unsigned *v)
{
    char pat[64]; char *p;
    (void)snprintf(pat, sizeof(pat), "\"%s\"", key); p = strstr(s, pat);
    if (!p || !(p = strchr(p, ':'))) return 0;
    *v = (unsigned)strtoul(p + 1, NULL, 10); return 1;
}
static int string_val(const char *s, const char *key, char *out, size_t out_sz)
{
    char pat[64];
    const char *p;
    size_t i = 0u;
    if (!out || out_sz == 0u) return 0;
    (void)snprintf(pat, sizeof(pat), "\"%s\"", key);
    p = strstr(s, pat);
    if (!p || !(p = strchr(p + strlen(pat), ':'))) return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (*p != '"') return 0;
    p++;
    while (*p != '\0' && *p != '"') {
        if (i + 1u >= out_sz) return 0;
        out[i++] = *p++;
    }
    if (*p != '"') return 0;
    out[i] = '\0';
    return 1;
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
        char crit_buf[16];
        if (!end) break;
        char save = end[1]; end[1] = 0;
        if (number(p,"task_id",&id)) {
            if (n >= (int)SCHED_MAX_TASKS || !number(p,"period_ms",&period) || !number(p,"deadline_ms",&deadline) ||
                !number(p,"budget_ms",&budget) || !number(p,"prio",&prio) ||
                !string_val(p,"criticality",crit_buf,sizeof(crit_buf))) { end[1]=save; return 0; }
            tasks[n].task_id=(uint16_t)id; tasks[n].period_ms=period; tasks[n].deadline_ms=deadline;
            tasks[n].budget_ms=budget; tasks[n].priority=(int)prio;
            if (strcmp(crit_buf,"high")==0) tasks[n].criticality = CRIT_HIGH;
            else if (strcmp(crit_buf,"mid")==0) tasks[n].criticality = CRIT_MID;
            else if (strcmp(crit_buf,"low")==0) tasks[n].criticality = CRIT_LOW;
            else { end[1]=save; return 0; }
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
    sched_policy_t policy; const char *path, *csv; FILE *f; size_t i;
    int is_v2 = 0;
    const char *policy_str = NULL;
    ads_v2_config_t v2_cfg;
    memset(&v2_cfg, 0, sizeof(v2_cfg));
    if (argc != 4) { fprintf(stderr,"usage: sim_main <fifo|fp|edf|ads|ads_v2> <config.json> <output.csv>\n"); return 2; }
    is_v2 = !strcmp(argv[1],"ads_v2");
    policy = !strcmp(argv[1],"fifo")?SCHED_FIFO:!strcmp(argv[1],"fp")?SCHED_FIXED_PRIO:!strcmp(argv[1],"edf")?SCHED_EDF:(!strcmp(argv[1],"ads")||is_v2)?SCHED_ADS:(sched_policy_t)-1;
    if ((int)policy < 0) { fprintf(stderr,"invalid policy\n"); return 2; }
    policy_str = is_v2 ? "ads_v2" : policy_name(policy);
    path=argv[2]; csv=argv[3]; memset(&cfg,0,sizeof(cfg));
    if (!load_config(path,&cfg,tasks)) { fprintf(stderr,"invalid or unsupported config: %s\n",path); return 2; }
    r=&g_result; memset(r,0,sizeof(*r));
    if (is_v2) {
        ads_v2_config_init_default(&v2_cfg);
        if (sim_run_ads_v2(&cfg, &v2_cfg, r) != OWL_OK) return 4;
    } else {
        if (sim_run(policy, &cfg, r) != OWL_OK) return 4;
    }
    f=fopen(csv,"wb"); if(!f) return 5;
    fprintf(f,"job_id,task_id,policy,release_ms,deadline_ms,start_ms,started,finish_ms,exec_ms,budget_ms,wait_ms,response_ms,status,censored,missed,overrun\n");
    for(i=0;i<r->jobs && i<SIM_MAX_EVENTS;i++) {
        const sim_job_record_t *q=&r->job_records[i];
        const char *status=q->status==SIM_JOB_COMPLETE?"complete":q->status==SIM_JOB_DROPPED?"dropped":
                           q->status==SIM_JOB_OVERRUN?"overrun":q->status==SIM_JOB_CENSORED?"censored":"pending";
        unsigned missed=(q->status==SIM_JOB_DROPPED || q->status==SIM_JOB_OVERRUN)?1u:0u;
        unsigned overrun=q->status==SIM_JOB_OVERRUN?1u:0u;
        unsigned response=(q->status==SIM_JOB_COMPLETE || q->status==SIM_JOB_DROPPED || q->status==SIM_JOB_OVERRUN)?q->finish_ms-q->release_ms:0u;
        unsigned wait=q->started?q->start_ms-q->release_ms:0u;
        fprintf(f,"%u,%u,%s,%u,%u,%u,%u,%u,%u,%u,%u,%u,%s,%u,%u,%u\n",
                q->id,q->task_id,policy_str,q->release_ms,q->deadline_ms,q->start_ms,q->started,
                q->finish_ms,q->exec_ms,q->budget_ms,wait,response,status,
                q->status==SIM_JOB_CENSORED?1u:0u,missed,overrun);
    }
    fclose(f);
    {
        char meta_path[1024]; FILE *mf;
        if (snprintf(meta_path,sizeof(meta_path),"%s.metrics.csv",csv) >= (int)sizeof(meta_path)) return 6;
        mf=fopen(meta_path,"wb"); if(!mf)return 5;
        fprintf(mf,"duration_ms,context_switches,preempts,censored_jobs\n%u,%u,%u,%u\n",cfg.duration_ms,r->context_switches,r->preempts,r->censored);
        fclose(mf);
    }
    printf("policy=%s seed=%u duration_ms=%u jobs=%u completions=%u misses=%u overruns=%u censored=%u preempts=%u context_switches=%u cpu_utilization=%.6f events=%u",
        policy_str,cfg.seed,r->now_ms,r->jobs,r->completions,r->misses,r->overruns,r->censored,r->preempts,r->context_switches,
        (double)r->executed_ms/(double)cfg.duration_ms,(unsigned)r->event_count);
    if (is_v2) {
        printf(" flags=0x%02x ewma=%u vd=%u severe=%u",
               (unsigned)v2_cfg.flags, (unsigned)v2_cfg.ewma_alpha_pct,
               (unsigned)v2_cfg.vd_scale_pct, (unsigned)v2_cfg.severe_miss_th_pm);
    }
    printf("\n");
    return 0;
}
