/**
 * @file uav_health.h
 * @brief RK1 健康服务的客户端库 libRK1_UAV_Health.so：应用登记自己，实时线程报告心跳。C 接口，C 和 C++ 都能用。
 *
 *   // 启动时，在普通线程里登记一次
 *   rk1_health_client_options_t options;
 *   rk1_health_client_options_init(&options);
 *   snprintf(options.app_name, sizeof options.app_name, "navigation");
 *   options.heartbeat_period_ms = 100;                 // 承诺至少每 100 ms 报告一次
 *   rk1_health_client_t *health = rk1_health_client_open(&options);
 *
 *   rk1_health_heartbeat(health);                      // 实时循环里，每个周期一次
 *
 *   rk1_health_client_close(health);                   // 正常退出前，先停下实时线程
 *
 * 约定：
 *   - 健康服务没有安装、没有启动或中途重启，都不影响应用。登记由库在后台完成，服务重启后自动恢复，实时接口始终可用。
 *   - 没有调用 rk1_health_client_close() 就结束的应用按“异常退出”报告：崩溃、被 kill、直接从 main() 返回都算。
 *     收到 SIGTERM 时应当正常收尾并注销，否则 systemctl stop 也会被报告为异常退出。
 *   - 一个句柄是一条登记。一个进程可以有多条，例如每个关键线程一条，名称要不同。
 */
#ifndef RK1_UAV_HEALTH_H
#define RK1_UAV_HEALTH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RK1_HEALTH_API __attribute__((visibility("default")))

#define RK1_HEALTH_APP_NAME_MAX 64      /**< 应用名称的长度上限，含结尾的 0 */
#define RK1_HEALTH_APP_VERSION_MAX 32   /**< 应用版本的长度上限，含结尾的 0 */
#define RK1_HEALTH_SOCKET_PATH_MAX 108

/** 应用自己报告的状态 */
enum rk1_health_app_state {
    RK1_HEALTH_APP_UNSET = 0,      /**< 没有报告过 */
    RK1_HEALTH_APP_OK = 1,         /**< 正常 */
    RK1_HEALTH_APP_DEGRADED = 2,   /**< 降级运行：服务记一条警告 */
    RK1_HEALTH_APP_FAILED = 3,     /**< 不能完成自己的工作：服务记一条错误 */
};

typedef struct rk1_health_client rk1_health_client_t;

/** 登记内容。先用 rk1_health_client_options_init() 填默认值，再改需要的项。 */
typedef struct rk1_health_client_options {
    uint32_t structure_size;              /**< 由 init 填写 */
    uint32_t heartbeat_period_ms;         /**< 心跳周期，1–60000，默认 250 */
    uint32_t allowed_missed_heartbeats;   /**< 连续缺几次仍算正常，1–100，默认 2。
                                               超过 周期 ×（次数 + 1）没有心跳，服务报告“心跳停止” */
    uint32_t startup_timeout_ms;          /**< 登记后最迟多久要有第一次心跳，100–3600000，默认 30000 */
    uint32_t progress_timeout_ms;         /**< 进度值最多多久不变，0–3600000，默认 0 = 不检查 */
    uint32_t open_timeout_ms;             /**< open 最多等服务多久，0–10000，默认 500 */
    char app_name[RK1_HEALTH_APP_NAME_MAX];         /**< UTF-8，默认是程序文件名 */
    char app_version[RK1_HEALTH_APP_VERSION_MAX];   /**< UTF-8，默认为空 */
    char socket_path[RK1_HEALTH_SOCKET_PATH_MAX];   /**< 为空时用环境变量 RK1_UAV_HEALTH_SOCKET，
                                                         再没有就用 /run/rk1/uav-healthd.sock */
} rk1_health_client_options_t;

RK1_HEALTH_API void rk1_health_client_options_init(rk1_health_client_options_t *options);

/* ---- 普通线程用 ---------------------------------------------------------------------------------------------------- */

/** 登记一个应用。最多等待 open_timeout_ms；没有等到服务时照样返回可用的句柄，登记在后台继续。
 *  options 为 NULL 时全部用默认值。只有内存不足时返回 NULL，下面各个接口都接受 NULL。
 *  库会建立一个普通优先级的线程 rk1-health：平时一直睡眠，只在服务重启时醒来重新登记。 */
RK1_HEALTH_API rk1_health_client_t *rk1_health_client_open(const rk1_health_client_options_t *options);

/** 正常注销并释放句柄。调用前先停下使用这个句柄的线程。
 *  fork() 出来的子进程调用时只释放自己的资源，不注销父进程的登记。 */
RK1_HEALTH_API void rk1_health_client_close(rk1_health_client_t *client);

/** 0 = 已登记，服务正在看护。负数 = 现在没有登记的原因：
 *  -ENOENT、-ECONNREFUSED 服务没有安装或没有启动；-EINPROGRESS 服务还没有答复；-ENOSPC 登记已满（64 个）；
 *  -EPROTO 服务和库的协议版本不同；-EINVAL 登记内容超出范围（此时不会再尝试）；其他是系统错误。
 *  后台线程创建失败时返回对应的负错误码（如 -EAGAIN），已发出的登记会注销。资源恢复后应关闭句柄再打开。 */
RK1_HEALTH_API int rk1_health_client_status(const rk1_health_client_t *client);

/** 取一份当前报告，内容见 rk1/uav_health_protocol.h 的 struct rk1_health_report。
 *  socket_path 为 NULL 或空时的取法与 options.socket_path 相同。
 *  返回报告的字节数；失败返回负的 errno，其中 -ENOBUFS 表示缓冲区不够（RK1_HEALTH_REPORT_MAX 一定够）。 */
RK1_HEALTH_API int rk1_health_query(const char *socket_path, void *buffer, size_t size, uint32_t timeout_ms);

/* ---- 实时线程用 ------------------------------------------------------------------------------------------------------
 * 每个调用只对本应用自己的状态块做一次无锁的原子写：不分配内存，不加锁，没有系统调用，不等待任何人。
 * 返回 0；句柄为 NULL 或参数不合法时返回 -EINVAL。服务定期查看状态块，
 * 因此状态和故障位要保持到下一次变化，持续时间短于一个查看间隔的值可能看不到。 */

/** 报告一次心跳 */
RK1_HEALTH_API int rk1_health_heartbeat(rk1_health_client_t *client);

/** 报告进度：任何会随工作推进而变化的数，例如周期计数。设置了 progress_timeout_ms 时，长时间不变即报告“进度停滞” */
RK1_HEALTH_API int rk1_health_set_progress(rk1_health_client_t *client, uint64_t progress);

/** 报告状态，取值见 enum rk1_health_app_state */
RK1_HEALTH_API int rk1_health_set_state(rk1_health_client_t *client, uint32_t state);

/** 报告故障位，含义由应用自定，0 = 没有故障 */
RK1_HEALTH_API int rk1_health_set_fault_bits(rk1_health_client_t *client, uint32_t fault_bits);

#ifdef __cplusplus
}
#endif

#endif /* RK1_UAV_HEALTH_H */
