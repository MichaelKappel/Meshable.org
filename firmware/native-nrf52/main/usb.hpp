#pragma once
// The cable (v0.1.264): a drive with the routes, and a serial line with the log.
#include "meshable/tracker/log.hpp"

namespace meshable::usb {
void begin(const tracker::PlaceLog& log);
void service();       // often: every millisecond while it is in use
bool in_use();        // a computer is at the other end
bool asked();         // somebody wants to know how it is: tracker/check.hpp
bool drive_wanted();  // it opened the serial line at 1200 baud: the update drive
}  // namespace meshable::usb
