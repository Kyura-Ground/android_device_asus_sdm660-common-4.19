/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <linux/types.h>
#include <linux/netlink.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include <android-base/logging.h>

#include "thermalMonitor.h"

#define UEVENT_BUF 1024

#define HYST_FMT "change@/devices/virtual/thermal/thermal_zone%d\n\
	ACTION=change\n\
	DEVPATH=/devices/virtual/thermal/thermal_zone%d\n\
	SUBSYSTEM=thermal\n\
	NAME=%29s\n\
	TEMP=%d\n\
	HYST=%d\n\
	EVENT=%d\n"

#define TRIP_FMT "change@/devices/virtual/thermal/thermal_zone%d\n\
	ACTION=change\n\
	DEVPATH=/devices/virtual/thermal/thermal_zone%d\n\
	SUBSYSTEM=thermal\n\
	NAME=%29s\n\
	TEMP=%d\n\
	TRIP=%d\n\
	EVENT=%d\n"

namespace aidl::android::hardware::thermal::implementation {

using parseCB = std::function<void(char *inp_buf, ssize_t len)>;
using pollCB = std::function<bool()>;

void thermal_monitor_uevent(const parseCB &parse_cb, const pollCB &stopPollCB,
                            const std::function<void()> &sample_cb) {
    struct pollfd pfd;
    char buf[UEVENT_BUF] = {0};
    int sz = 64 * 1024;
    struct sockaddr_nl nls;

    memset(&nls, 0, sizeof(nls));
    nls.nl_family = AF_NETLINK;
    nls.nl_groups = 0xffffffff;

    pfd.events = POLLIN;
    pfd.fd = socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC,
                    NETLINK_KOBJECT_UEVENT);
    if (pfd.fd < 0) {
        LOG(ERROR) << "socket creation error:" << errno;
    } else {
        setsockopt(pfd.fd, SOL_SOCKET, SO_RCVBUF, &sz, sizeof(sz));
        if (bind(pfd.fd, (struct sockaddr *)&nls, sizeof(nls)) < 0) {
            LOG(ERROR) << "socket bind failed:" << errno;
            close(pfd.fd);
            pfd.fd = -1;
        }
    }

    // Some zones have no trips, and CPU caps start below the HAL's hot trip.
    // Keep sampling even when uevents are absent or the socket is unavailable.
    using Clock = std::chrono::steady_clock;
    constexpr auto sampleInterval = std::chrono::seconds(1);
    auto nextSample = Clock::now() + sampleInterval;

    while (!stopPollCB()) {
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
            nextSample - Clock::now()).count();
        const int timeout = static_cast<int>(std::max<int64_t>(0, remaining));
        const int err = poll(&pfd, 1, timeout);
        if (stopPollCB()) {
            LOG(INFO) << "Exiting uevent monitor";
            break;
        }
        if (err < 0 && errno != EINTR) {
            LOG(ERROR) << "Error in uevent poll:" << errno;
            if (pfd.fd >= 0) close(pfd.fd);
            pfd.fd = -1;
        } else if (err > 0) {
            if (pfd.revents & POLLIN) {
                const ssize_t len = recv(pfd.fd, buf, sizeof(buf) - 1, MSG_DONTWAIT);
                if (len > 0) {
                    buf[len] = '\0';
                    parse_cb(buf, len);
                }
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                close(pfd.fd);
                pfd.fd = -1;
            }
        }
        // A stream of unrelated uevents must not postpone temperature reads.
        if (Clock::now() >= nextSample) {
            sample_cb();
            nextSample = Clock::now() + sampleInterval;
        }
    }
    if (pfd.fd >= 0) close(pfd.fd);
}

ThermalMonitor::ThermalMonitor(const ueventMonitorCB &inp_cb,
                             const std::function<void()> &sample_cb)
    : cb(inp_cb), sample(sample_cb) {
    monitor_shutdown = false;
}

ThermalMonitor::~ThermalMonitor() {
    monitor_shutdown = true;
    if (th.joinable())
        th.join();
}

void ThermalMonitor::start() {
    th = std::thread(thermal_monitor_uevent,
        std::bind(&ThermalMonitor::parse_and_notify, this,
                  std::placeholders::_1, std::placeholders::_2),
        std::bind(&ThermalMonitor::stopPolling, this), sample);
}

void ThermalMonitor::parse_and_notify(char *inp_buf, ssize_t len) {
    int zone_num, temp, trip, ret = 0, event;
    char sensor_name[30] = "";

    if (len <= 0 || len >= UEVENT_BUF || inp_buf[len - 1] != '\0')
        return;
    std::string buf(inp_buf, len);
    std::replace(buf.begin(), buf.end(), '\0', ' ');

    if (!strstr(buf.c_str(), "SUBSYSTEM=thermal"))
        return;

    if (strstr(buf.c_str(), "TRIP=")) {
        ret = sscanf(buf.c_str(), TRIP_FMT, &zone_num, &zone_num, sensor_name,
                     &temp, &trip, &event);
    } else {
        ret = sscanf(buf.c_str(), HYST_FMT, &zone_num, &zone_num, sensor_name,
                     &temp, &trip, &event);
    }
    if (ret != 6) {
        LOG(ERROR) << "read error:" << ret << ". buf:" << buf;
        return;
    }
    cb(sensor_name, temp);
}

}  // namespace aidl::android::hardware::thermal::implementation
