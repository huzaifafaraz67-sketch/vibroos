#include <stdint.h>
#include <stddef.h>

/* Vibro microkernel. No libc, host imports, filesystem or UI code.
 * Tasks are cooperative worker-backed services, not machine processes.
 * Handles include generation numbers; closed slots cannot revive old handles.
 * The browser owns real threads, clocks and physical memory.
 */
#define TASKS 48
#define CAPS 192
#define MESSAGES 48
#define PAYLOAD 65536
#define EVENTS 128
#define BLOCKS 128
#define BLOCK_SIZE 256
#define TIMERS 64
#define READY 1
#define PAUSED 2
#define DEAD 0
#define SEND 1
#define ADMIN 2
#define ERR_HANDLE -1
#define ERR_ACCESS -2
#define ERR_FULL -3
#define ERR_RANGE -4
#define ERR_BUSY -5
#define ERR_STATE -6

static void zero(void *p, uint32_t n) {
    uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++) b[i] = 0;
}
static void copy(void *dst, const void *src, uint32_t n) {
    uint8_t *d = dst;
    const uint8_t *s = src;
    for (uint32_t i = 0; i < n; i++) d[i] = s[i];
}

typedef struct {
    uint32_t generation;
    uint32_t state;
    uint32_t priority;
    uint32_t runs;
    uint32_t quota;
    uint32_t memory;
    uint32_t last;
    uint32_t service;
} Task;
typedef struct {
    uint32_t generation;
    uint32_t active;
    uint32_t owner;
    uint32_t target;
    uint32_t rights;
} Capability;
typedef struct {
    uint32_t active;
    uint32_t source;
    uint32_t target;
    uint32_t operation;
    uint32_t token;
    uint32_t size;
    uint32_t sequence;
    uint8_t bytes[PAYLOAD];
} Message;
typedef struct {
    uint32_t time;
    uint32_t type;
    uint32_t task;
    uint32_t value;
} Event;
typedef struct {
    uint32_t active;
    uint32_t owner;
    uint32_t due;
    uint32_t period;
    uint32_t token;
    uint32_t fired;
} Timer;

static Task tasks[TASKS];
static Capability caps[CAPS];
static Message messages[MESSAGES];
static Event events[EVENTS];
static Timer timers[TIMERS];
static uint8_t blocks[BLOCKS][BLOCK_SIZE];
static uint32_t block_owner[BLOCKS];
static uint8_t input[PAYLOAD];
static uint32_t ticks;
static uint32_t event_count;
static uint32_t sequence;
static uint32_t root;
static uint32_t cursor;
static uint32_t sent;
static uint32_t rejected;

static uint32_t handle(uint32_t index, uint32_t generation) {
    return (generation << 8) | (index + 1);
}
static int task_index(uint32_t h) {
    uint32_t slot = (h & 255);
    if (!slot || slot > TASKS) return ERR_HANDLE;
    slot--;
    if (tasks[slot].state == DEAD) return ERR_HANDLE;
    if ((h >> 8) != tasks[slot].generation) return ERR_HANDLE;
    return (int)slot;
}
static int cap_index(uint32_t h) {
    uint32_t slot = h & 255;
    if (!slot || slot > CAPS) return ERR_HANDLE;
    slot--;
    if (!caps[slot].active || caps[slot].generation != (h >> 8)) return ERR_HANDLE;
    return (int)slot;
}
static void log_event(uint32_t type, uint32_t task, uint32_t value) {
    Event *e = &events[event_count++ % EVENTS];
    e->time = ticks;
    e->type = type;
    e->task = task;
    e->value = value;
}
static uint32_t next_generation(uint32_t previous) {
    return (previous % 0x7fffff) + 1;
}

uint32_t kernel_version(void) { return 0x00020000; }
uintptr_t buffer_ptr(void) { return (uintptr_t)input; }
uint32_t buffer_size(void) { return PAYLOAD; }
uint32_t root_handle(void) { return root; }

int task_create(uint32_t authority, uint32_t service, uint32_t priority) {
    if (root && authority != root) return ERR_ACCESS;
    if (priority > 7) return ERR_RANGE;
    for (uint32_t i = 0; i < TASKS; i++) {
        if (tasks[i].state != DEAD) continue;
        uint32_t generation = next_generation(tasks[i].generation);
        zero(&tasks[i], sizeof(Task));
        tasks[i].generation = generation;
        tasks[i].state = READY;
        tasks[i].priority = priority;
        tasks[i].quota = 16;
        tasks[i].service = service;
        uint32_t h = handle(i, generation);
        log_event(1, h, service);
        return (int)h;
    }
    return ERR_FULL;
}

int task_destroy(uint32_t authority, uint32_t h) {
    if (authority != root || h == root) return ERR_ACCESS;
    int i = task_index(h);
    if (i < 0) return i;
    tasks[i].state = DEAD;
    for (uint32_t c = 0; c < CAPS; c++) {
        if (caps[c].owner == h || caps[c].target == h) caps[c].active = 0;
    }
    for (uint32_t m = 0; m < MESSAGES; m++) {
        if (messages[m].source == h || messages[m].target == h) messages[m].active = 0;
    }
    for (uint32_t b = 0; b < BLOCKS; b++) {
        if (block_owner[b] == h) {
            zero(blocks[b], BLOCK_SIZE);
            block_owner[b] = 0;
        }
    }
    for (uint32_t t = 0; t < TIMERS; t++) {
        if (timers[t].owner == h) timers[t].active = 0;
    }
    log_event(2, h, 0);
    return 0;
}
int task_state(uint32_t authority, uint32_t h, uint32_t state) {
    if (authority != root || h == root) return ERR_ACCESS;
    int i = task_index(h);
    if (i < 0) return i;
    if (state != READY && state != PAUSED) return ERR_RANGE;
    tasks[i].state = state;
    log_event(3, h, state);
    return 0;
}
int task_priority(uint32_t authority, uint32_t h, uint32_t priority) {
    if (authority != root) return ERR_ACCESS;
    int i = task_index(h);
    if (i < 0) return i;
    if (priority > 7) return ERR_RANGE;
    tasks[i].priority = priority;
    return 0;
}
int task_quota(uint32_t authority, uint32_t h, uint32_t quota) {
    if (authority != root) return ERR_ACCESS;
    int i = task_index(h);
    if (i < 0) return i;
    if (!quota || quota > BLOCKS || quota < tasks[i].memory) return ERR_RANGE;
    tasks[i].quota = quota;
    return 0;
}
int task_handle_at(uint32_t slot) {
    if (slot >= TASKS || tasks[slot].state == DEAD) return 0;
    return (int)handle(slot, tasks[slot].generation);
}
int task_info(uint32_t h, uint32_t field) {
    int i = task_index(h);
    if (i < 0) return i;
    Task *t = &tasks[i];
    switch (field) {
        case 0: return t->state;
        case 1: return t->priority;
        case 2: return t->runs;
        case 3: return t->quota;
        case 4: return t->memory;
        case 5: return t->service;
        default: return ERR_RANGE;
    }
}
int capability_grant(uint32_t authority, uint32_t owner, uint32_t target, uint32_t rights) {
    if (authority != root) return ERR_ACCESS;
    if (task_index(owner) < 0 || task_index(target) < 0) return ERR_HANDLE;
    if (!rights || (rights & ~(SEND | ADMIN))) return ERR_RANGE;
    for (uint32_t c = 0; c < CAPS; c++) {
        if (caps[c].active) continue;
        caps[c].generation = next_generation(caps[c].generation);
        caps[c].active = 1;
        caps[c].owner = owner;
        caps[c].target = target;
        caps[c].rights = rights;
        int result = handle(c, caps[c].generation);
        log_event(4, owner, target);
        return result;
    }
    return ERR_FULL;
}
int capability_revoke(uint32_t authority, uint32_t h) {
    if (authority != root) return ERR_ACCESS;
    int c = cap_index(h);
    if (c < 0) return c;
    caps[c].active = 0;
    log_event(5, caps[c].owner, h);
    return 0;
}
int capability_check(uint32_t owner, uint32_t h, uint32_t rights) {
    int c = cap_index(h);
    if (c < 0) return c;
    if (caps[c].owner != owner) return ERR_ACCESS;
    if ((caps[c].rights & rights) != rights) return ERR_ACCESS;
    if (task_index(owner) < 0 || task_index(caps[c].target) < 0) return ERR_HANDLE;
    return (int)caps[c].target;
}
int ipc_send(uint32_t owner, uint32_t capability, uint32_t operation, uint32_t token, uint32_t size) {
    int target = capability_check(owner, capability, SEND);
    if (target < 0) {
        rejected++;
        log_event(6, owner, capability);
        return target;
    }
    if (size > PAYLOAD) return ERR_RANGE;
    int source = task_index(owner);
    if (source < 0) return source;
    if (tasks[source].state != READY) return ERR_STATE;
    for (uint32_t m = 0; m < MESSAGES; m++) {
        Message *msg = &messages[m];
        if (msg->active) continue;
        msg->active = 1;
        msg->source = owner;
        msg->target = target;
        msg->operation = operation;
        msg->token = token;
        msg->size = size;
        msg->sequence = ++sequence;
        copy(msg->bytes, input, size);
        sent++;
        log_event(7, owner, target);
        return (int)m;
    }
    return ERR_FULL;
}
/* Age increases the scheduling score to prevent priority starvation.
 * Round-robin scan order is the tie breaker.
 */
int scheduler_next(uint32_t authority) {
    if (authority != root) return ERR_ACCESS;
    int selected = -1;
    uint32_t best = 0;
    for (uint32_t offset = 0; offset < TASKS; offset++) {
        uint32_t i = (cursor + offset) % TASKS;
        if (tasks[i].state != READY) continue;
        uint32_t h = handle(i, tasks[i].generation);
        int pending = 0;
        for (uint32_t m = 0; m < MESSAGES; m++) {
            if (messages[m].active == 1 && messages[m].target == h) pending = 1;
        }
        if (!pending) continue;
        uint32_t age = ticks - tasks[i].last;
        if (age > 10000) age = 10000;
        uint32_t score = age + tasks[i].priority * 4 + 1;
        if (selected < 0 || score > best) {
            selected = (int)i;
            best = score;
        }
    }
    if (selected < 0) return 0;
    tasks[selected].runs++;
    tasks[selected].last = ticks;
    cursor = ((uint32_t)selected + 1) % TASKS;
    return handle((uint32_t)selected, tasks[selected].generation);
}
int ipc_receive(uint32_t owner) {
    int t = task_index(owner);
    if (t < 0) return t;
    if (tasks[t].state != READY) return ERR_STATE;
    int selected = -1;
    uint32_t oldest = 0;
    for (uint32_t m = 0; m < MESSAGES; m++) {
        Message *msg = &messages[m];
        if (msg->active != 1 || msg->target != owner) continue;
        if (selected < 0 || (int32_t)(msg->sequence - oldest) < 0) {
            selected = (int)m;
            oldest = msg->sequence;
        }
    }
    if (selected < 0) return ERR_BUSY;
    messages[selected].active = 2;
    return selected;
}
int message_info(uint32_t slot, uint32_t field) {
    if (slot >= MESSAGES || !messages[slot].active) return ERR_HANDLE;
    Message *m = &messages[slot];
    switch (field) {
        case 0: return m->source;
        case 1: return m->target;
        case 2: return m->operation;
        case 3: return m->token;
        case 4: return m->size;
        case 5: return (uintptr_t)m->bytes;
        case 6: return m->active;
        default: return ERR_RANGE;
    }
}
int ipc_complete(uint32_t authority, uint32_t slot) {
    if (authority != root) return ERR_ACCESS;
    if (slot >= MESSAGES || !messages[slot].active) return ERR_HANDLE;
    log_event(8, messages[slot].target, messages[slot].token);
    messages[slot].active = 0;
    return 0;
}
int memory_allocate(uint32_t owner) {
    int t = task_index(owner);
    if (t < 0) return t;
    if (tasks[t].memory >= tasks[t].quota) return ERR_FULL;
    for (uint32_t b = 0; b < BLOCKS; b++) {
        if (block_owner[b]) continue;
        block_owner[b] = owner;
        tasks[t].memory++;
        zero(blocks[b], BLOCK_SIZE);
        log_event(9, owner, b);
        return b;
    }
    return ERR_FULL;
}
int memory_release(uint32_t owner, uint32_t block) {
    int t = task_index(owner);
    if (t < 0) return t;
    if (block >= BLOCKS) return ERR_RANGE;
    if (block_owner[block] != owner) return ERR_ACCESS;
    zero(blocks[block], BLOCK_SIZE);
    block_owner[block] = 0;
    tasks[t].memory--;
    return 0;
}
int memory_ptr(uint32_t owner, uint32_t block) {
    if (task_index(owner) < 0) return ERR_HANDLE;
    if (block >= BLOCKS) return ERR_RANGE;
    if (block_owner[block] != owner) return ERR_ACCESS;
    return (uintptr_t)blocks[block];
}
int timer_create(uint32_t owner, uint32_t delay, uint32_t period, uint32_t token) {
    if (task_index(owner) < 0) return ERR_HANDLE;
    if (!delay || delay > 1000000 || period > 1000000) return ERR_RANGE;
    for (uint32_t i = 0; i < TIMERS; i++) {
        if (timers[i].active) continue;
        timers[i].active = 1;
        timers[i].owner = owner;
        timers[i].due = ticks + delay;
        timers[i].period = period;
        timers[i].token = token;
        timers[i].fired = 0;
        return i;
    }
    return ERR_FULL;
}
int timer_cancel(uint32_t owner, uint32_t id) {
    if (id >= TIMERS) return ERR_RANGE;
    if (timers[id].owner != owner) return ERR_ACCESS;
    timers[id].active = 0;
    timers[id].fired = 0;
    return 0;
}
int timer_poll(uint32_t owner, uint32_t id) {
    if (id >= TIMERS) return ERR_RANGE;
    if (timers[id].owner != owner) return ERR_ACCESS;
    uint32_t count = timers[id].fired;
    timers[id].fired = 0;
    return count;
}
void kernel_tick(uint32_t elapsed) {
    if (elapsed > 1000) elapsed = 1000;
    ticks += elapsed;
    for (uint32_t i = 0; i < TIMERS; i++) {
        Timer *t = &timers[i];
        if (!t->active || (int32_t)(ticks - t->due) < 0) continue;
        uint32_t count = t->period ? ((ticks - t->due) / t->period + 1) : 1;
        t->fired += count;
        log_event(10, t->owner, t->token);
        if (t->period) t->due += count * t->period;
        else t->active = 0;
    }
}
uint32_t event_total(void) { return event_count; }
int event_info(uint32_t index, uint32_t field) {
    if (index >= event_count || event_count - index > EVENTS) return ERR_RANGE;
    Event *e = &events[index % EVENTS];
    switch (field) {
        case 0: return e->time;
        case 1: return e->type;
        case 2: return e->task;
        case 3: return e->value;
        default: return ERR_RANGE;
    }
}
uint32_t kernel_stat(uint32_t field) {
    uint32_t count = 0;
    switch (field) {
        case 0: return ticks;
        case 1:
            for (uint32_t i = 0; i < TASKS; i++) if (tasks[i].state) count++;
            return count;
        case 2:
            for (uint32_t i = 0; i < CAPS; i++) if (caps[i].active) count++;
            return count;
        case 3:
            for (uint32_t i = 0; i < MESSAGES; i++) if (messages[i].active) count++;
            return count;
        case 4:
            for (uint32_t i = 0; i < BLOCKS; i++) if (block_owner[i]) count++;
            return count * BLOCK_SIZE;
        case 5: return sent;
        case 6: return rejected;
        case 7: return sizeof(tasks) + sizeof(caps) + sizeof(messages) + sizeof(blocks);
        default: return 0;
    }
}
uint32_t kernel_init(void) {
    /* Invalidate all task/capability handles across a soft reset. */
    for (uint32_t i = 0; i < TASKS; i++) tasks[i].state = DEAD;
    for (uint32_t i = 0; i < CAPS; i++) caps[i].active = 0;
    zero(messages, sizeof(messages));
    zero(block_owner, sizeof(block_owner));
    zero(blocks, sizeof(blocks));
    zero(timers, sizeof(timers));
    zero(events, sizeof(events));
    ticks = event_count = sequence = cursor = sent = rejected = 0;
    root = 0;
    root = task_create(0, 0, 7);
    return root;
}
