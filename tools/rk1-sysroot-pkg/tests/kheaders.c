/* The sysroot's kernel headers must match the board's kernel, Linux 5.10 (openEuler 22.03 LTS SP3):
   check the version and use two interfaces of it (CAN FD frames, io_uring's tee of Linux 5.8). */
#include <linux/can.h>
#include <linux/io_uring.h>
#include <linux/version.h>
#include <stdio.h>

_Static_assert(LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0) && LINUX_VERSION_CODE < KERNEL_VERSION(5, 11, 0),
               "kernel headers are not those of Linux 5.10");

int main(void)
{
    printf("RK1 kernel headers %d.%d: CANFD_MAX_DLEN %d, IORING_OP_TEE %d\n",
           LINUX_VERSION_CODE >> 16, (LINUX_VERSION_CODE >> 8) & 0xff, CANFD_MAX_DLEN, (int)IORING_OP_TEE);
    return 0;
}
