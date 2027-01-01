// The device's log: the last lines, until somebody reads them over USB.
#include "log.hpp"
#include "chip.hpp"
#include <FreeRTOS.h>
#include <cstdarg>
#include <cstdio>
#include <task.h>

namespace meshable::device_log_lines {
namespace {
char room[3072];
std::size_t in, out;
void put(char c) {
    room[in] = c;
    in = (in + 1) % sizeof room;
    if (in == out) out = (out + 1) % sizeof room;  // the oldest goes
}
}  // namespace

std::size_t read(char* to, std::size_t n) {
    std::size_t k = 0;
    taskENTER_CRITICAL();
    while (k < n && out != in) {
        to[k++] = room[out];
        out = (out + 1) % sizeof room;
    }
    taskEXIT_CRITICAL();
    return k;
}

}  // namespace meshable::device_log_lines

extern "C" void device_log(char level, const char* tag, const char* format, ...) {
    using namespace meshable;
    char line[160];
    const int head = std::snprintf(line, sizeof line, "%c (%lu) %s: ", level,
                                   static_cast<unsigned long>(chip::now_ms()), tag);
    va_list list;
    va_start(list, format);
    (void)std::vsnprintf(line + head, sizeof line - static_cast<unsigned>(head), format, list);
    va_end(list);
    taskENTER_CRITICAL();
    for (const char* c = line; *c; ++c)
        device_log_lines::put(*c);
    device_log_lines::put('\r');
    device_log_lines::put('\n');
    taskEXIT_CRITICAL();
}
