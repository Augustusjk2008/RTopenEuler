// The names of codes and states in the log and in the output of rk1-healthctl
#ifndef RK1_UAV_HEALTH_NAMES_H
#define RK1_UAV_HEALTH_NAMES_H

#include "rk1/uav_health.h"
#include "rk1/uav_health_protocol.h"

namespace rk1::health {

inline const char *fault_name(uint32_t code) {
    switch (code) {
    case RK1_HEALTH_FAULT_HEARTBEAT_STOPPED: return "heartbeat-stopped";
    case RK1_HEALTH_FAULT_APP_EXITED: return "app-exited";
    case RK1_HEALTH_FAULT_STARTUP_TIMEOUT: return "startup-timeout";
    case RK1_HEALTH_FAULT_PROGRESS_STALLED: return "progress-stalled";
    case RK1_HEALTH_FAULT_APP_FAILED: return "app-failed";
    case RK1_HEALTH_FAULT_APP_DEGRADED: return "app-degraded";
    case RK1_HEALTH_FAULT_APP_FAULT_BITS: return "app-fault-bits";
    case RK1_HEALTH_FAULT_DATA_UNAVAILABLE: return "data-unavailable";
    case RK1_HEALTH_FAULT_DATA_LOW_SPACE: return "data-low-space";
    case RK1_HEALTH_FAULT_TEMPERATURE_HIGH: return "temperature-high";
    case RK1_HEALTH_FAULT_LINK_DOWN: return "link-down";
    default: return "unknown";
    }
}

inline uint32_t fault_severity(uint32_t code) {
    switch (code) {
    case RK1_HEALTH_FAULT_APP_DEGRADED:
    case RK1_HEALTH_FAULT_APP_FAULT_BITS:
    case RK1_HEALTH_FAULT_DATA_LOW_SPACE:
    case RK1_HEALTH_FAULT_TEMPERATURE_HIGH:
        return RK1_HEALTH_SEVERITY_WARNING;
    default:
        return RK1_HEALTH_SEVERITY_ERROR;
    }
}

inline const char *overall_name(uint32_t overall) {
    switch (overall) {
    case RK1_HEALTH_OVERALL_HEALTHY: return "healthy";
    case RK1_HEALTH_OVERALL_DEGRADED: return "degraded";
    case RK1_HEALTH_OVERALL_FAULT: return "fault";
    default: return "unknown";
    }
}

inline const char *condition_name(uint32_t condition) {
    switch (condition) {
    case RK1_HEALTH_CONDITION_STARTING: return "starting";
    case RK1_HEALTH_CONDITION_OK: return "ok";
    case RK1_HEALTH_CONDITION_DEGRADED: return "degraded";
    case RK1_HEALTH_CONDITION_FAILED: return "failed";
    case RK1_HEALTH_CONDITION_STOPPED: return "stopped";
    default: return "unknown";
    }
}

inline const char *app_state_name(uint32_t state) {
    switch (state) {
    case RK1_HEALTH_APP_UNSET: return "unset";
    case RK1_HEALTH_APP_OK: return "ok";
    case RK1_HEALTH_APP_DEGRADED: return "degraded";
    case RK1_HEALTH_APP_FAILED: return "failed";
    default: return "invalid";
    }
}

inline const char *data_state_name(uint32_t state) {
    switch (state) {
    case RK1_HEALTH_DATA_NOT_WATCHED: return "not-watched";
    case RK1_HEALTH_DATA_OK: return "ok";
    case RK1_HEALTH_DATA_NOT_MOUNTED: return "not-mounted";
    case RK1_HEALTH_DATA_READ_ONLY: return "read-only";
    default: return "unknown";
    }
}

}  // namespace rk1::health

#endif
