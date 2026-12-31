#pragma once
#include <cstddef>
struct Queue;
using QueueHandle_t = Queue*;
Queue* xQueueCreate(int, size_t);
int xQueueSend(Queue*, const void*, int);
int xQueueReceive(Queue*, void*, int);
void vQueueDelete(Queue*);
