/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#ifndef THERMAL_THERMAL_MONITOR_H__
#define THERMAL_THERMAL_MONITOR_H__

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace aidl::android::hardware::thermal::implementation {

using ueventMonitorCB = std::function<void(std::string sensor_name, int temp)>;
using thermalPollCB = std::function<void()>;

class ThermalMonitor {
public:
    ThermalMonitor(const ueventMonitorCB &inp_cb, const thermalPollCB &poll_cb);
    ~ThermalMonitor();

    void parse_and_notify(char *inp_buf, ssize_t len);
    bool stopPolling() {
        return monitor_shutdown;
    }
    void start();
    void stop();

private:
    std::thread th;
    std::atomic<bool> monitor_shutdown{false};
    ueventMonitorCB cb;
    thermalPollCB poll_cb;
};

}  // namespace aidl::android::hardware::thermal::implementation

#endif  // THERMAL_THERMAL_MONITOR_H__
