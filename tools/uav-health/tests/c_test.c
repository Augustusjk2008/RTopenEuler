/* The two headers and the library in a C program that knows nothing of C++. */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "rk1/uav_health.h"
#include "rk1/uav_health_protocol.h"

int main(void) {
    static union {
        struct rk1_health_report head;
        unsigned char bytes[RK1_HEALTH_REPORT_MAX];
    } report;
    rk1_health_client_options_t options;
    rk1_health_client_options_init(&options);
    snprintf(options.app_name, sizeof options.app_name, "c-program");
    snprintf(options.socket_path, sizeof options.socket_path, "/nonexistent/socket");
    options.heartbeat_period_ms = 100;
    rk1_health_client_t *health = rk1_health_client_open(&options);
    int good = health != NULL && rk1_health_client_status(health) == -ENOENT;
    good = good && rk1_health_heartbeat(health) == 0 && rk1_health_set_progress(health, 1) == 0;
    good = good && rk1_health_set_state(health, RK1_HEALTH_APP_OK) == 0 && rk1_health_set_fault_bits(health, 0) == 0;
    good = good && rk1_health_query("/nonexistent/socket", &report, sizeof report, 100) == -ENOENT;
    rk1_health_client_close(health);
    printf("C program: %s\n", good ? "ok" : "FAILED");
    return good ? 0 : 1;
}
