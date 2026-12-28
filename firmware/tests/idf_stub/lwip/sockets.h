#pragma once
// API-shape double: Wi-Fi never starts here (tests/wifi_stub has one that does).
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
