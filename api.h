#ifndef VIBRO_API_H
#define VIBRO_API_H
#include <stdint.h>
#include <stddef.h>
uint32_t kernel_init(void);
uint32_t root_handle(void);
void kernel_tick(uint32_t elapsed);
uintptr_t buffer_ptr(void);
uint32_t buffer_size(void);
int task_create(uint32_t authority,uint32_t service,uint32_t priority);
int task_destroy(uint32_t authority,uint32_t task);
int task_state(uint32_t authority,uint32_t task,uint32_t state);
int task_info(uint32_t task,uint32_t field);
int task_handle_at(uint32_t slot);
int task_priority(uint32_t authority,uint32_t task,uint32_t value);
int capability_grant(uint32_t authority,uint32_t owner,uint32_t target,uint32_t rights);
int ipc_send(uint32_t owner,uint32_t cap,uint32_t operation,uint32_t token,uint32_t size);
int ipc_receive(uint32_t owner);
int ipc_complete(uint32_t authority,uint32_t slot);
int message_info(uint32_t slot,uint32_t field);
int scheduler_next(uint32_t authority);
int memory_allocate(uint32_t owner);
int memory_release(uint32_t owner,uint32_t block);
uint32_t kernel_stat(uint32_t field);
uint32_t event_total(void);
int event_info(uint32_t index,uint32_t field);
void vfs_init(void);
uintptr_t vfs_path_ptr(void);
uintptr_t vfs_destination_ptr(void);
uintptr_t vfs_data_ptr(void);
int vfs_create(uint32_t directory);
int vfs_write(uint32_t size);
int vfs_read(void);
int vfs_remove(void);
int vfs_rename(void);
int vfs_lookup(void);
int vfs_node_info(uint32_t node,uint32_t field);
uint32_t vfs_stat(uint32_t field);
uintptr_t vfs_snapshot_ptr(void);
uint32_t vfs_snapshot_capacity(void);
uint32_t vfs_snapshot_export(void);
int vfs_snapshot_import(uint32_t size);
uintptr_t calc_input_ptr(void);
uint32_t calc_evaluate(void);
double calc_result(void);
uint32_t calc_error_position(void);
#endif
