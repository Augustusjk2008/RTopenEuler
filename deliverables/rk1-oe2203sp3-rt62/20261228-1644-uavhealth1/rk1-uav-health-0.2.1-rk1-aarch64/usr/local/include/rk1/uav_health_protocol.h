/**
 * @file uav_health_protocol.h
 * @brief RK1 健康服务的协议，版本 2：状态块、登记报文和健康报告。
 *
 * 写应用不需要本文件，用 rk1/uav_health.h。需要自己解析健康报告（rk1_health_query() 的结果）时才用到它。
 *
 * 套接字：/run/rk1/uav-healthd.sock，AF_UNIX，SOCK_SEQPACKET，每条报文一次收发。一个连接只做一件事：
 *   登记  应用建立 256 字节的 memfd 状态块并封住大小（F_SEAL_SHRINK、F_SEAL_GROW、F_SEAL_SEAL），把描述符随
 *         rk1_health_register 发给服务，收到 rk1_health_reply。此后应用只写状态块，服务只读。连接断开即登记结束：
 *         断开前 closed 为 1 是正常注销，否则是异常退出。
 *   查询  发送只有报文头的 RK1_HEALTH_MESSAGE_QUERY，收到一条 rk1_health_report，服务随即关闭连接。
 * 时间除另有说明外都是 CLOCK_MONOTONIC 的纳秒数。字节序是小端。
 */
#ifndef RK1_UAV_HEALTH_PROTOCOL_H
#define RK1_UAV_HEALTH_PROTOCOL_H

#include <stddef.h>
#include <stdint.h>

#define RK1_HEALTH_PROTOCOL_VERSION 2u
#define RK1_HEALTH_MAGIC 0x48314B52u   /* 四个字节依次是 'R' 'K' '1' 'H' */
#define RK1_HEALTH_DEFAULT_SOCKET "/run/rk1/uav-healthd.sock"
#define RK1_HEALTH_MAX_APPS 64u
#define RK1_HEALTH_MAX_FAULTS 256u

/** 应用的状态块。应用用原子操作写 64 字节以后的各项，服务只读映射。 */
struct rk1_health_block {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint8_t reserved0[56];
    uint64_t heartbeats;   /**< 心跳次数，每次加一 */
    uint64_t progress;
    uint32_t state;        /**< enum rk1_health_app_state */
    uint32_t fault_bits;
    uint32_t closed;       /**< 1 = 应用已正常注销 */
    uint8_t reserved1[164];
};

enum rk1_health_message_type {
    RK1_HEALTH_MESSAGE_REGISTER = 1,   /**< 应用 → 服务，附带状态块的描述符 */
    RK1_HEALTH_MESSAGE_REPLY = 2,      /**< 服务 → 应用；查询失败时也用它答复 */
    RK1_HEALTH_MESSAGE_QUERY = 3,      /**< 查询者 → 服务，只有报文头 */
    RK1_HEALTH_MESSAGE_REPORT = 4,     /**< 服务 → 查询者 */
};

struct rk1_health_header {
    uint32_t magic;
    uint16_t version;
    uint16_t type;
    uint32_t size;   /**< 整条报文的字节数 */
    uint32_t reserved;
};

struct rk1_health_register {
    struct rk1_health_header header;
    uint32_t heartbeat_period_ms;
    uint32_t allowed_missed_heartbeats;
    uint32_t startup_timeout_ms;
    uint32_t progress_timeout_ms;
    char app_name[64];
    char app_version[32];
    uint8_t reserved[32];
};

struct rk1_health_reply {
    struct rk1_health_header header;   /**< version 是服务的协议版本 */
    int32_t status;                    /**< 0，或负的 errno */
    uint32_t slot;
    uint8_t reserved[8];
};

/** 总体状态，由尚未结束的故障决定 */
enum rk1_health_overall {
    RK1_HEALTH_OVERALL_HEALTHY = 0,    /**< 没有故障 */
    RK1_HEALTH_OVERALL_DEGRADED = 1,   /**< 只有警告 */
    RK1_HEALTH_OVERALL_FAULT = 2,      /**< 至少一个错误 */
};

enum rk1_health_severity {
    RK1_HEALTH_SEVERITY_WARNING = 1,
    RK1_HEALTH_SEVERITY_ERROR = 2,
};

enum rk1_health_fault_code {
    RK1_HEALTH_FAULT_HEARTBEAT_STOPPED = 0x1001,   /**< 错误。detail：失去心跳的毫秒数 */
    RK1_HEALTH_FAULT_APP_EXITED = 0x1002,          /**< 错误。没有注销就结束；同名应用再次登记时解除 */
    RK1_HEALTH_FAULT_STARTUP_TIMEOUT = 0x1003,     /**< 错误。登记后迟迟没有第一次心跳 */
    RK1_HEALTH_FAULT_PROGRESS_STALLED = 0x1004,    /**< 错误。有心跳，但进度值长时间不变 */
    RK1_HEALTH_FAULT_APP_FAILED = 0x1005,          /**< 错误。应用报告 FAILED。detail：状态值 */
    RK1_HEALTH_FAULT_APP_DEGRADED = 0x1006,        /**< 警告。应用报告 DEGRADED */
    RK1_HEALTH_FAULT_APP_FAULT_BITS = 0x1007,      /**< 警告。应用报告了故障位。detail：故障位 */
    RK1_HEALTH_FAULT_DATA_UNAVAILABLE = 0x2001,    /**< 错误。detail：enum rk1_health_data_state */
    RK1_HEALTH_FAULT_DATA_LOW_SPACE = 0x2002,      /**< 警告。detail：剩余 MiB */
    RK1_HEALTH_FAULT_TEMPERATURE_HIGH = 0x2003,    /**< 警告。detail：千分之一摄氏度 */
    RK1_HEALTH_FAULT_LINK_DOWN = 0x2004,           /**< 错误。source 是接口名，瞬断也会报告 */
};

enum rk1_health_data_state {
    RK1_HEALTH_DATA_NOT_WATCHED = 0,
    RK1_HEALTH_DATA_OK = 1,
    RK1_HEALTH_DATA_NOT_MOUNTED = 2,
    RK1_HEALTH_DATA_READ_ONLY = 3,
};

/** 服务对一个应用的判断 */
enum rk1_health_condition {
    RK1_HEALTH_CONDITION_STARTING = 1,   /**< 已登记，还没有第一次心跳 */
    RK1_HEALTH_CONDITION_OK = 2,
    RK1_HEALTH_CONDITION_DEGRADED = 3,   /**< 有心跳，应用自己报告了降级或故障位 */
    RK1_HEALTH_CONDITION_FAILED = 4,     /**< 有心跳，但进度停滞或应用报告不能工作 */
    RK1_HEALTH_CONDITION_STOPPED = 5,    /**< 心跳停止，或迟迟没有第一次心跳 */
};

#define RK1_HEALTH_NO_TEMPERATURE INT32_MIN   /* 没有可读的温度传感器 */

/** 健康报告：本结构之后依次是 app_count 个 rk1_health_app 和 fault_count 个 rk1_health_fault */
struct rk1_health_report {
    struct rk1_health_header header;
    uint64_t now_ns;                 /**< 生成报告的时刻 */
    uint64_t started_ns;             /**< 服务启动的时刻 */
    uint32_t overall;                /**< enum rk1_health_overall */
    uint32_t active_faults;
    uint32_t app_count;
    uint32_t app_size;               /**< 每个 rk1_health_app 的字节数 */
    uint32_t fault_count;            /**< 含已结束的故障 */
    uint32_t fault_size;             /**< 每个 rk1_health_fault 的字节数 */
    uint32_t stopped_apps;           /**< 其中心跳停止的应用数 */
    uint32_t sample_interval_ms;
    uint64_t missed_heartbeats;      /**< 服务启动以来缺少的心跳次数，含已经离开的应用，按登记周期估算 */
    uint32_t apps_closed;            /**< 服务启动以来正常注销的次数 */
    uint32_t apps_exited;            /**< 服务启动以来异常退出的次数 */
    uint32_t cpu_permille;
    uint32_t memory_used_permille;
    int32_t temperature_millicelsius;   /**< 各传感器的最高值，或 RK1_HEALTH_NO_TEMPERATURE */
    uint32_t data_state;             /**< enum rk1_health_data_state */
    uint64_t data_free_bytes;
    uint64_t data_total_bytes;
    uint32_t links_watched;          /**< 配置要求保持连接的接口数 */
    uint32_t links_down;
    char service_version[16];
    uint8_t reserved[120];
};

struct rk1_health_app {
    uint32_t slot;
    int32_t pid;
    uint32_t uid;
    uint32_t condition;              /**< enum rk1_health_condition */
    uint32_t reported_state;         /**< enum rk1_health_app_state */
    uint32_t fault_bits;
    uint32_t heartbeat_period_ms;
    uint32_t allowed_missed_heartbeats;
    uint32_t startup_timeout_ms;
    uint32_t progress_timeout_ms;
    uint64_t registered_ns;
    uint64_t process_started_ns;     /**< 进程启动时刻，CLOCK_BOOTTIME；0 = 不知道 */
    uint64_t heartbeats;
    uint64_t heartbeat_age_ns;       /**< 距上次看到心跳变化的时间，误差不超过一个查看间隔 */
    uint64_t longest_silence_ns;     /**< 看到的最长一次没有心跳的时间 */
    uint64_t missed_heartbeats;
    uint64_t progress;
    uint64_t progress_age_ns;
    char name[64];
    char version[32];
    uint8_t reserved[24];
};

struct rk1_health_fault {
    uint32_t code;          /**< enum rk1_health_fault_code */
    uint32_t severity;      /**< enum rk1_health_severity */
    uint32_t active;        /**< 正处于这个故障的实例数，0 = 已结束 */
    uint32_t occurrences;   /**< 服务启动以来发生的次数 */
    uint64_t first_ns;      /**< 第一次发生 */
    uint64_t last_ns;       /**< 最近一次发生 */
    uint64_t ended_ns;      /**< 结束的时刻，0 = 尚未结束 */
    int32_t pid;            /**< 最近一次发生时的进程，系统故障为 0 */
    uint32_t detail;
    char source[64];        /**< 应用名、接口名或目录 */
    uint8_t reserved[16];
};

#define RK1_HEALTH_REPORT_MAX (sizeof(struct rk1_health_report) + \
                               RK1_HEALTH_MAX_APPS * sizeof(struct rk1_health_app) + \
                               RK1_HEALTH_MAX_FAULTS * sizeof(struct rk1_health_fault))

#ifdef __cplusplus
#define RK1_HEALTH_CHECK_LAYOUT(condition) static_assert(condition, #condition)
#else
#define RK1_HEALTH_CHECK_LAYOUT(condition) _Static_assert(condition, #condition)
#endif
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_block) == 256);
RK1_HEALTH_CHECK_LAYOUT(offsetof(struct rk1_health_block, heartbeats) == 64);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_header) == 16);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_register) == 160);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_reply) == 32);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_report) == 256);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_app) == 224);
RK1_HEALTH_CHECK_LAYOUT(sizeof(struct rk1_health_fault) == 128);
RK1_HEALTH_CHECK_LAYOUT(sizeof(long long) == 8 && __GCC_ATOMIC_LLONG_LOCK_FREE == 2);   /* 8 字节原子操作不用锁 */
RK1_HEALTH_CHECK_LAYOUT(sizeof(int) == 4 && __GCC_ATOMIC_INT_LOCK_FREE == 2);

#endif /* RK1_UAV_HEALTH_PROTOCOL_H */
