#include "sched_internal.h"

static int heap_less(const sched_impl_t *impl, uint8_t a, uint8_t b)
{
    if (impl->strategy_cmp != NULL) {
        return impl->strategy_cmp(impl, a, b);
    }
    return sched_heap_less_default(impl, a, b);
}

int sched_heap_less_default(const sched_impl_t *impl, uint8_t lhs, uint8_t rhs)
{
    const job_t *a = &impl->jobs[lhs];
    const job_t *b = &impl->jobs[rhs];
    if (a->release_ms != b->release_ms) return a->release_ms < b->release_ms;
    if (a->job_id != b->job_id) return a->job_id < b->job_id;
    return lhs < rhs;
}

static void heap_swap(sched_impl_t *impl, uint8_t a, uint8_t b)
{
    uint8_t tmp = impl->heap[a];
    impl->heap[a] = impl->heap[b];
    impl->heap[b] = tmp;
    impl->heap_pos[impl->heap[a]] = (int8_t)a;
    impl->heap_pos[impl->heap[b]] = (int8_t)b;
}

static void sift_up(sched_impl_t *impl, uint8_t pos)
{
    while (pos > 0u) {
        uint8_t parent = (uint8_t)((pos - 1u) / 2u);
        if (!heap_less(impl, impl->heap[pos], impl->heap[parent])) break;
        heap_swap(impl, pos, parent);
        pos = parent;
    }
}

static void sift_down(sched_impl_t *impl, uint8_t pos)
{
    for (;;) {
        uint8_t left = (uint8_t)(pos * 2u + 1u);
        uint8_t right = (uint8_t)(left + 1u);
        uint8_t best = pos;
        if (left < impl->heap_size &&
            heap_less(impl, impl->heap[left], impl->heap[best])) best = left;
        if (right < impl->heap_size &&
            heap_less(impl, impl->heap[right], impl->heap[best])) best = right;
        if (best == pos) break;
        heap_swap(impl, pos, best);
        pos = best;
    }
}

void sched_heap_clear(sched_impl_t *impl)
{
    uint8_t i;
    impl->heap_size = 0u;
    for (i = 0u; i < SCHED_MAX_TASKS; ++i) impl->heap_pos[i] = -1;
}

int sched_heap_push(sched_impl_t *impl, uint8_t job_index)
{
    uint8_t pos;
    if (impl == NULL || job_index >= SCHED_MAX_TASKS ||
        impl->heap_size >= SCHED_MAX_TASKS || impl->heap_pos[job_index] >= 0)
        return 0;
    pos = impl->heap_size++;
    impl->heap[pos] = job_index;
    impl->heap_pos[job_index] = (int8_t)pos;
    sift_up(impl, pos);
    return 1;
}

int sched_heap_pop(sched_impl_t *impl, uint8_t *job_index)
{
    uint8_t root;
    if (impl == NULL || job_index == NULL || impl->heap_size == 0u) return 0;
    root = impl->heap[0];
    *job_index = root;
    impl->heap_pos[root] = -1;
    --impl->heap_size;
    if (impl->heap_size > 0u) {
        impl->heap[0] = impl->heap[impl->heap_size];
        impl->heap_pos[impl->heap[0]] = 0;
        sift_down(impl, 0u);
    }
    return 1;
}

int sched_heap_remove(sched_impl_t *impl, uint8_t job_index)
{
    int8_t found;
    uint8_t pos;
    if (impl == NULL || job_index >= SCHED_MAX_TASKS) return 0;
    found = impl->heap_pos[job_index];
    if (found < 0 || (uint8_t)found >= impl->heap_size) return 0;
    pos = (uint8_t)found;
    impl->heap_pos[job_index] = -1;
    --impl->heap_size;
    if (pos != impl->heap_size) {
        impl->heap[pos] = impl->heap[impl->heap_size];
        impl->heap_pos[impl->heap[pos]] = (int8_t)pos;
        if (pos > 0u &&
            heap_less(impl, impl->heap[pos], impl->heap[(pos - 1u) / 2u]))
            sift_up(impl, pos);
        else
            sift_down(impl, pos);
    }
    return 1;
}

void sched_heap_rebuild(sched_impl_t *impl)
{
    int i;
    if (impl == NULL) return;
    for (i = (int)impl->heap_size / 2 - 1; i >= 0; --i)
        sift_down(impl, (uint8_t)i);
}
