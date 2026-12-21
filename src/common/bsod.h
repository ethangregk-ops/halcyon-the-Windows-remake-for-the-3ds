#ifndef HALCYON_BSOD_H
#define HALCYON_BSOD_H
#include "gfx.h"
/* exception numbers shown on the blue screen */
enum { BSOD_IRQ = 0x00, BSOD_UNDEF = 0x06, BSOD_PABT = 0x0B, BSOD_STACK = 0x0C, BSOD_TEST = 0x0D, BSOD_DABT = 0x0E };
typedef struct { u32 r[13], sp, lr, pc, cpsr, far, fsr; } CrashRegs;
void bsod_show(int code, const char *detail, const CrashRegs *regs);   /* never returns */
void halcyon_fatal(int code, const char *detail);                       /* never returns */
extern int bsod_cur_x, bsod_cur_y;
void bsod_ui_ready(void);                     /* from now on A can close the program in front */
/* platform */
int  plat_crash_wait(int can_continue, int can_wait);   /* 1: A (carry on), 0: START (restart), 2: B (wait) */
int  bsod_hang(const char *prog, u32 pc, u32 secs);      /* "not responding": 1 close it, 2 wait, 0 restart */
extern volatile u32 plat_heartbeat;          /* goes up while Halcyon is responding */
void plat_crash_resume(void);                 /* back to the main loop on a fresh stack (never returns) */
void ui_recover(void);                        /* close the program in front after an error */
#endif
