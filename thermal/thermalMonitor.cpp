/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <unistd.h>
#include <poll.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <map>
#include <string_view>

#include <android-base/logging.h>
#include <android-base/parseint.h>
#include <android-base/unique_fd.h>
#include <cutils/uevent.h>

#include "thermalMonitor.h"

#define UEVENT_BUF 1024

namespace aidl::android::hardware::thermal::implementation {

using parseCB = std::function<void(char *inp_buf, ssize_t len)>;
using pollCB = std::function<bool()>;

void thermal_monitor_uevent(const parseCB &parse_cb, const pollCB &stopPollCB,
                            const thermalPollCB &poll_cb) {
    ::android::base::unique_fd fd(uevent_open_socket(64 * 1024, true));
    if (fd.get() < 0) {
        PLOG(ERROR) << "Cannot open thermal uevent socket";
    }

    struct pollfd pfd = {fd.get(), POLLIN, 0};
    char buf[UEVENT_BUF];
    LOG(DEBUG) << "Listening for uevent";

    auto nextPoll = std::chrono::steady_clock::now();
    while (!stopPollCB()) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextPoll) {
            poll_cb();
            nextPoll = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        }
        const auto remaining = nextPoll - std::chrono::steady_clock::now();
        const int timeout = std::max<int>(0,
            std::chrono::ceil<std::chrono::milliseconds>(remaining).count());
        int ret = poll(&pfd, 1, timeout);
        if (ret < 0) {
            if (errno == EINTR)
                continue;
            PLOG(ERROR) << "Error in uevent poll";
            pfd.fd = -1;
            continue;
        }
        if (stopPollCB())
            break;
        if (ret == 0)
            continue;
        if (!(pfd.revents & POLLIN)) {
            LOG(ERROR) << "Unexpected thermal uevent socket state";
            pfd.fd = -1;
            continue;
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

ThermalMonitor::ThermalMonitor(const ueventMonitorCB &inp_cb, const thermalPollCB &poll_cb)
    : cb(inp_cb), poll_cb(poll_cb) {}

ThermalMonitor::~ThermalMonitor() {
    stop();
}

void ThermalMonitor::stop() {
    monitor_shutdown = true;
    if (th.joinable())
        th.join();
}

void ThermalMonitor::start() {
    th = std::thread(thermal_monitor_uevent,
        std::bind(&ThermalMonitor::parse_and_notify, this,
                  std::placeholders::_1, std::placeholders::_2),
        std::bind(&ThermalMonitor::stopPolling, this), poll_cb);
}

void ThermalMonitor::parse_and_notify(char *inp_buf, ssize_t len) {
    if (len <= 0 || len >= UEVENT_BUF)
        return;

    const char *end = inp_buf + len;
    const char *field_end = static_cast<const char *>(memchr(inp_buf, '\0', len));
    if (field_end == nullptr)
        return;

    std::string_view header(inp_buf, field_end - inp_buf);
    constexpr std::string_view prefix = "change@/devices/virtual/thermal/thermal_zone";
    if (header.substr(0, prefix.size()) != prefix ||
        !::android::base::ParseInt<int>(std::string(header.substr(prefix.size())), nullptr, 0))
        return;

    std::map<std::string_view, std::string_view> fields;
    for (const char *field = field_end + 1; field < end; field = field_end + 1) {
        field_end = static_cast<const char *>(memchr(field, '\0', end - field));
        if (field_end == nullptr)
            return;
        if (field == field_end)
            continue;

        std::string_view entry(field, field_end - field);
        size_t separator = entry.find('=');
        if (separator == std::string_view::npos || separator == 0 ||
            !fields.emplace(entry.substr(0, separator), entry.substr(separator + 1)).second)
            return;
    }

    const auto get_field = [&fields](std::string_view key) -> std::string_view {
        auto it = fields.find(key);
        return it == fields.end() ? std::string_view{} : it->second;
    };

    std::string_view name = get_field("NAME");
    std::string_view trip = get_field("TRIP");
    std::string_view hyst = get_field("HYST");
    int temp = 0;
    if (get_field("ACTION") != "change" || get_field("SUBSYSTEM") != "thermal" ||
        get_field("DEVPATH") != header.substr(sizeof("change@") - 1) || name.empty() ||
        fields.count("TRIP") == fields.count("HYST") ||
        !::android::base::ParseInt(std::string(get_field("TEMP")), &temp) ||
        !::android::base::ParseInt<int>(std::string(trip.empty() ? hyst : trip), nullptr) ||
        !::android::base::ParseInt<int>(std::string(get_field("EVENT")), nullptr))
        return;

    LOG(DEBUG) << "Thermal uevent for " << name << " at " << temp;
    cb(std::string(name), temp);
}

}  // namespace aidl::android::hardware::thermal::implementation
