/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <unistd.h>
#include <poll.h>
#include <cerrno>
#include <cstring>

#include <android-base/logging.h>
#include <android-base/unique_fd.h>
#include <cutils/uevent.h>

#include "thermalMonitor.h"

#define UEVENT_BUF 1024

#define HYST_FMT "change@/devices/virtual/thermal/thermal_zone%d\n\
	ACTION=change\n\
	DEVPATH=/devices/virtual/thermal/thermal_zone%d\n\
	SUBSYSTEM=thermal\n\
	NAME=%s\n\
	TEMP=%d\n\
	HYST=%d\n\
	EVENT=%d\n"

#define TRIP_FMT "change@/devices/virtual/thermal/thermal_zone%d\n\
	ACTION=change\n\
	DEVPATH=/devices/virtual/thermal/thermal_zone%d\n\
	SUBSYSTEM=thermal\n\
	NAME=%s\n\
	TEMP=%d\n\
	TRIP=%d\n\
	EVENT=%d\n"

namespace aidl::android::hardware::thermal::implementation {

using parseCB = std::function<void(char *inp_buf, ssize_t len)>;
using pollCB = std::function<bool()>;

void thermal_monitor_uevent(const parseCB &parse_cb, const pollCB &stopPollCB) {
    ::android::base::unique_fd fd(uevent_open_socket(64 * 1024, true));
    if (fd.get() < 0) {
        PLOG(ERROR) << "Cannot open thermal uevent socket";
        return;
    }

    struct pollfd pfd = {fd.get(), POLLIN, 0};
    char buf[UEVENT_BUF];
    LOG(DEBUG) << "Listening for uevent";

    while (!stopPollCB()) {
        if (poll(&pfd, 1, -1) < 0) {
            if (errno == EINTR)
                continue;
            PLOG(ERROR) << "Error in uevent poll";
            break;
        }
        if (stopPollCB())
            break;
        if (!(pfd.revents & POLLIN)) {
            LOG(ERROR) << "Unexpected thermal uevent socket state";
            break;
        }

        ssize_t len = uevent_kernel_multicast_recv(fd.get(), buf, sizeof(buf));
        if (len <= 0) {
            if (len < 0)
                PLOG(ERROR) << "Cannot read thermal uevent";
            continue;
        }
        if (static_cast<size_t>(len) >= sizeof(buf)) {
            LOG(WARNING) << "Discarding oversized thermal uevent";
            continue;
        }

        buf[len] = '\0';
        parse_cb(buf, len);
    }
}

ThermalMonitor::ThermalMonitor(const ueventMonitorCB &inp_cb)
    : cb(inp_cb) {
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
        std::bind(&ThermalMonitor::stopPolling, this));
}

void ThermalMonitor::parse_and_notify(char *inp_buf, ssize_t len) {
    int zone_num, temp, trip, ret = 0, event;
    ssize_t i = 0;
    char sensor_name[30] = "", buf[UEVENT_BUF] = {0};

    LOG(DEBUG) << "monitor received thermal uevent: " << inp_buf;

    while (i < len) {
        if (i >= UEVENT_BUF) return;
        ret = snprintf(buf + i, UEVENT_BUF - i, "%s ", inp_buf + i);
        if (ret == (int)(strlen(inp_buf + i) + 1))
            i += ret;
        else
            return;
    }

    if (!strstr(buf, "SUBSYSTEM=thermal"))
        return;

    if (strstr(buf, "TRIP=")) {
        ret = sscanf(buf, TRIP_FMT, &zone_num, &zone_num, sensor_name,
                     &temp, &trip, &event);
    } else {
        ret = sscanf(buf, HYST_FMT, &zone_num, &zone_num, sensor_name,
                     &temp, &trip, &event);
    }
    if (ret <= 0 || ret == EOF) {
        LOG(ERROR) << "read error:" << ret << ". buf:" << buf;
        return;
    }
    cb(sensor_name, temp);
}

}  // namespace aidl::android::hardware::thermal::implementation
