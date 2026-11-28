/*
 * Copyright (c) 2020, The Linux Foundation. All rights reserved.
 *
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <android-base/logging.h>

#include "thermalUtils.h"

namespace aidl::android::hardware::thermal::implementation {

ThermalUtils::ThermalUtils(const ueventCB &inp_cb)
    : cfg(),
      cmnInst(),
      cb(inp_cb),
      monitor(std::bind(&ThermalUtils::ueventParse, this,
                         std::placeholders::_1,
                         std::placeholders::_2),
              [this] {
                  std::vector<Temperature> readings;
                  readTemperatures(false, TemperatureType::UNKNOWN, readings);
              }) {
    int ret = 0;
    std::vector<struct therm_sensor> sensorList;
    std::vector<struct target_therm_cfg> therm_cfg = cfg.fetchConfig();

    is_sensor_init = false;
    is_cdev_init = false;

    ret = cmnInst.initThermalZones(therm_cfg);
    if (ret > 0) {
        is_sensor_init = true;
        sensorList = cmnInst.fetch_sensor_list();
        std::lock_guard<std::mutex> _lock(sens_cb_mutex);
        for (const struct therm_sensor& sensor : sensorList) {
            struct therm_sensor& sens = thermalConfig[sensor.sensor_name];
            sens = sensor;
            if (cmnInst.read_temperature(sens) < 0)
                continue;
            updateCaps(sens);
            cmnInst.estimateSeverity(sens);
            cmnInst.initThreshold(sens);
        }
    }
    ret = cmnInst.initCdev();
    if (ret > 0) {
        is_cdev_init = true;
        cdevList = cmnInst.fetch_cdev_list();
    }
    if (is_sensor_init)
        monitor.start();
}

void ThermalUtils::updateCaps(const struct therm_sensor& sens) {
    if (sens.t.type == TemperatureType::CPU && std::isfinite(sens.t.value))
        caps.update(sens.sensor_name, std::llround(sens.t.value * sens.mulFactor));
}

void ThermalUtils::Notify(struct therm_sensor& sens) {
    updateCaps(sens);
    int severity = cmnInst.estimateSeverity(sens);
    if (severity != -1) {
        LOG(INFO) << "sensor: " << sens.sensor_name
                  << " temperature: " << sens.t.value
                  << " old: " << (int)sens.lastThrottleStatus
                  << " new: " << (int)sens.t.throttlingStatus;
        cb(sens.t);
        cmnInst.initThreshold(sens);
    }
}

void ThermalUtils::ueventParse(std::string sensor_name, int temp) {
    LOG(INFO) << "uevent triggered for sensor: " << sensor_name;
    std::lock_guard<std::mutex> _lock(sens_cb_mutex);
    if (thermalConfig.find(sensor_name) == thermalConfig.end()) {
        LOG(DEBUG) << "sensor is not monitored:" << sensor_name;
        return;
    }
    struct therm_sensor& sens = thermalConfig[sensor_name];
    sens.t.value = (float)temp / (float)sens.mulFactor;
    return Notify(sens);
}

int ThermalUtils::readTemperatures(bool filterType, TemperatureType type,
                                    std::vector<Temperature>& temp) {
    int ret = 0;

    std::lock_guard<std::mutex> _lock(sens_cb_mutex);
    for (auto it = thermalConfig.begin(); it != thermalConfig.end(); it++) {
        struct therm_sensor& sens = it->second;

        if (filterType && sens.t.type != type)
            continue;
        ret = cmnInst.read_temperature(sens);
        if (ret >= 0)
            Notify(sens);
        // AIDL keeps offline sensors in the list with an unavailable (NaN) value.
        temp.push_back(sens.t);
    }

    return temp.size();
}

int ThermalUtils::readTemperatureThreshold(bool filterType, TemperatureType type,
                                            std::vector<TemperatureThreshold>& thresh) {
    for (auto it = thermalConfig.begin(); it != thermalConfig.end(); it++) {
        struct therm_sensor& sens = it->second;

        if (filterType && sens.t.type != type)
            continue;
        thresh.push_back(sens.thresh);
    }

    return thresh.size();
}

int ThermalUtils::readCdevStates(bool filterType, CoolingType type,
                                  std::vector<CoolingDevice>& cdev_out) {
    int ret = 0;

    for (struct therm_cdev cdev : cdevList) {
        if (filterType && cdev.c.type != type)
            continue;
        ret = cmnInst.read_cdev_state(cdev);
        if (ret < 0)
            return ret;
        cdev_out.push_back(cdev.c);
    }

    return cdev_out.size();
}

}  // namespace aidl::android::hardware::thermal::implementation
