#pragma once
#include <cstdint>
#include <cstddef>

int64_t my_pid();
int64_t mono_ms();
void sleep_ms(int ms);
void format_time(char *buf, size_t size);
bool self_path(char *buf, size_t size);
void setup_ctrl_c(void (*handler)());