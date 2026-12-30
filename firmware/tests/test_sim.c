#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sim_core.h"
static int fails;
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); fails++; } } while(0)
int main(void)
{
    const ads_task_param_t tasks[] = {
        {1,20,20,5,10,CRIT_HIGH}, {2,25,25,7,5,CRIT_LOW}, {3,40,40,8,20,CRIT_MID}
    };
    sim_config_t c={250,2,50,2026,tasks,3,NULL}; sim_result_t *a=(sim_result_t*)malloc(sizeof(*a)), *b=(sim_result_t*)malloc(sizeof(*b));
    int p; CHECK(a && b); if(!a||!b) return 1;
    for(p=SCHED_FIFO;p<=SCHED_ADS;p++) {
        CHECK(sim_run((sched_policy_t)p,&c,a)==OWL_OK); CHECK(sim_run((sched_policy_t)p,&c,b)==OWL_OK);
        CHECK(a->event_count==b->event_count); CHECK(a->jobs>0); CHECK(a->now_ms==c.duration_ms);
        CHECK(memcmp(a->events,b->events,a->event_count*sizeof(a->events[0]))==0);
    }
    {
        const ads_task_param_t overload_edge[]={{1,10,10,1,1,CRIT_HIGH}};
        c.tasks=overload_edge;c.task_count=1;c.duration_ms=5;c.seed=7;
        CHECK(sim_run(SCHED_EDF,&c,a)==OWL_OK); CHECK(a->overruns>0);
        { size_t k; int saw_release=0,saw_start=0,saw_overrun=0,saw_complete=0;
          for(k=0;k<a->event_count;k++){ if(a->events[k].event==LOG_EVT_RELEASE)saw_release=1; if(a->events[k].event==LOG_EVT_START)saw_start=1; if(a->events[k].event==LOG_EVT_OVERRUN)saw_overrun=1; if(a->events[k].event==LOG_EVT_COMPLETE)saw_complete=1; }
          CHECK(saw_release&&saw_start&&saw_overrun); CHECK(!saw_complete); }
    }
    {
        const ads_task_param_t dense[]={{1,1,1,1,1,CRIT_HIGH}};
        c.tasks=dense;c.task_count=1;c.duration_ms=20000;c.quantum_ms=1;
        CHECK(sim_run(SCHED_EDF,&c,a)==OWL_ERR_FULL);
    }
    {
        const ads_task_param_t miss_set[]={{1,10,1,4,1,CRIT_HIGH},{2,10,1,4,2,CRIT_LOW}};
        c.tasks=miss_set;c.task_count=2;c.duration_ms=5;c.feedback_window_ms=50;
        CHECK(sim_run(SCHED_EDF,&c,a)==OWL_OK); CHECK(a->misses>0);
        { size_t k; int saw_miss=0; for(k=0;k<a->event_count;k++) if(a->events[k].event==LOG_EVT_MISS)saw_miss=1; CHECK(saw_miss); }
    }
    {
        const ads_task_param_t preempt_set[]={{1,100,100,80,1,CRIT_LOW},{2,10,10,8,2,CRIT_HIGH}};
        c.tasks=preempt_set;c.task_count=2;c.duration_ms=25;c.feedback_window_ms=50;
        CHECK(sim_run(SCHED_EDF,&c,a)==OWL_OK); CHECK(a->preempts>0);
        { size_t k; int saw_preempt=0; for(k=0;k<a->event_count;k++) if(a->events[k].event==LOG_EVT_PREEMPT)saw_preempt=1; CHECK(saw_preempt); }
    }
    c.quantum_ms=0; CHECK(sim_run(SCHED_EDF,&c,a)==OWL_ERR_PARAM);
    free(a);free(b); printf("sim checks=%u failures=%d\n",checks,fails); return fails?1:0;
}
