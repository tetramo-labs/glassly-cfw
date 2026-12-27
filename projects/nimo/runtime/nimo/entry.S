#include "ram.h"

#ifdef NIMO_1164
#define KICK_OFFSET 1889
#define KICK_REJOIN 0x042059e0
#define KICK_TAIL 0x042059f8
#define ANCS_INTAKE 0x042d0b7c
#define ANCS_REJOIN 0x0429eafa
#define HEAD_CALLBACK 0x0420a128
#define STILL_RESET 0x042a02f8
#define IMU_COPY 0x0424b214
#define IMU_COUNT -564
#define STOCK_SETTINGS 0x041f4a6a
#define HEAD_UP_DISPLAY 39
#else
#define KICK_OFFSET 1157
#define KICK_REJOIN 0x041f7044
#define KICK_TAIL 0x041f705c
#define ANCS_INTAKE 0x0428c846
#define ANCS_REJOIN 0x042767d8
#define HEAD_CALLBACK 0x041faeca
#define STILL_RESET 0x04277b18
#define IMU_COPY 0x0422c3a4
#define IMU_COUNT -556
#endif

    .section .text.entry, "ax"
    .balign 4
    .globl glassly_router_gate
glassly_router_gate:
    mv      a0, s1
    mv      a1, s2
    mv      a2, s5
    mv      a3, s4
    call    glassly_command
    bnez    a0, 1f
#ifdef NIMO_1164
    lui     a2, 0x43bc
    lui     a1, 0x43bc
    li      t1, 0x0428c5b4
    jr      t1
1:  li      t1, 0x0428c68c
    jr      t1
#else
    lui     a2, 0x4378
    mv      a4, s2
    mv      a5, s4
    li      t1, 0x0426e036
    jr      t1
1:
    li      t1, 0x0426e112
    jr      t1
#endif

    .balign 4
    .globl glassly_flush_gate
glassly_flush_gate:
#ifdef NIMO_1164
    mv      a4, s1
    mv      a3, s4
#else
    mv      a4, s2
    li      s3, 0
#endif
    li      t0, NIMO_RAM_BASE
    lbu     t1, NIMO_RAM_OWNED(t0)
    bnez    t1, 2f
    lw      a5, 16(a5)
    jr      a5
2:  lw      t1, NIMO_RAM_GATE_SKIPS(t0)
    addi    t1, t1, 1
    sw      t1, NIMO_RAM_GATE_SKIPS(t0)
    lbu     t1, NIMO_RAM_DARK(t0)
    bnez    t1, 3f
    li      t1, NIMO_LIT_FLAG
    li      t2, 1
    sb      t2, 0(t1)
    li      t1, NIMO_BLANK_TICKS
    sw      zero, 0(t1)
3:  li      a0, 0
    ret

    .balign 4
    .globl glassly_kick_gate
glassly_kick_gate:
    li      t0, NIMO_RAM_BASE
    lbu     t1, NIMO_RAM_OWNED(t0)
    bnez    t1, 4f
    lbu     a5, KICK_OFFSET(gp)
    beqz    a5, 3f
    addi    sp, sp, -32
    li      t1, KICK_REJOIN
    jr      t1
3:  li      t1, KICK_TAIL
    jr      t1
4:  lw      t1, NIMO_RAM_GATE_SKIPS(t0)
    addi    t1, t1, 1
    sw      t1, NIMO_RAM_GATE_SKIPS(t0)
    li      a0, 0
    ret

    .balign 4
    .globl glassly_input_gate
glassly_input_gate:
    li      t2, 0x7e28
    beq     a0, t2, 5f
    li      t2, 0x7e2d
    beq     a0, t2, 5f
    addi    t1, a0, -0x86
    sltiu   t2, t1, 2
    bnez    t2, 5f
    addi    t1, a0, -0x88
    sltiu   t2, t1, 5
    bnez    t2, 5f
    addi    t1, a0, -0x98
    sltiu   t2, t1, 2
    bnez    t2, 5f
    li      t2, 0xa8
    bne     a0, t2, 6f
5:  addi    sp, sp, -16
    sw      ra, 12(sp)
    sw      a0, 8(sp)
    sw      a1, 4(sp)
    sw      a2, 0(sp)
    call    glassly_input
    mv      t0, a0
    lw      ra, 12(sp)
    lw      a0, 8(sp)
    lw      a1, 4(sp)
    lw      a2, 0(sp)
    addi    sp, sp, 16
    beqz    t0, 6f
    ret
6:
#ifdef NIMO_1164
    addi    sp, sp, -416
    sw      s0, 408(sp)
    sw      s1, 404(sp)
    li      t1, 0x0421c386
#else
    addi    sp, sp, -128
    sw      s0, 120(sp)
    sw      s1, 116(sp)
    sw      s3, 108(sp)
    li      t1, 0x04208dda
#endif
    jr      t1

    .balign 4
    .globl glassly_ancs_intake_gate
glassly_ancs_intake_gate:
    addi    sp, sp, -16
    sw      ra, 12(sp)
    sw      a0, 8(sp)
    call    glassly_ancs_intake
    bnez    a0, 9f
    lw      a0, 8(sp)
    li      t1, ANCS_INTAKE
    jalr    ra, t1, 0
9:  lw      ra, 12(sp)
    addi    sp, sp, 16
    li      a2, 0x1ca
    ret

    .balign 4
    .globl glassly_ancs_whitelist_gate
glassly_ancs_whitelist_gate:
    addi    sp, sp, -32
    sw      ra, 28(sp)
    sw      a0, 24(sp)
    call    glassly_ancs_leased
    mv      t0, a0
    lw      a0, 24(sp)
    lw      ra, 28(sp)
    addi    sp, sp, 32
    beqz    t0, 10f
    li      a0, 1
    ret
10: addi    sp, sp, -16
    sw      s0, 8(sp)
    sw      s1, 4(sp)
    sw      ra, 12(sp)
    li      t1, ANCS_REJOIN
    jr      t1

    .balign 4
    .globl glassly_head_gate
glassly_head_gate:
    addi    sp, sp, -16
    sw      ra, 12(sp)
    sw      a0, 8(sp)
    call    glassly_head_event
    lw      a0, 8(sp)
    li      t1, HEAD_CALLBACK
    jalr    ra, t1, 0
    li      t1, STILL_RESET
    jalr    ra, t1, 0
    lw      ra, 12(sp)
    addi    sp, sp, 16
    ret

    .balign 4
    .globl glassly_imu_gate
glassly_imu_gate:
    addi    sp, sp, -16
    sw      ra, 12(sp)
    sw      a0, 8(sp)
    sw      a1, 4(sp)
    li      t1, IMU_COPY
    jalr    ra, t1, 0
    lw      a0, 8(sp)
    lw      a1, 4(sp)
    call    glassly_imu_batch
    lw      ra, 12(sp)
    addi    sp, sp, 16
    lhu     a1, IMU_COUNT(s0)
    ret

#if defined(NIMO_1164) && GLASSLY_CFW_REVISION >= 19
    .balign 4
    .globl glassly_head_up_gate
glassly_head_up_gate:
    addi    sp, sp, -16
    sw      ra, 12(sp)
    li      t1, STOCK_SETTINGS
    jalr    ra, t1, 0
    lbu     a5, HEAD_UP_DISPLAY(a0)
    li      t0, NIMO_RAM_BASE
    lbu     t1, NIMO_RAM_OWNED(t0)
    beqz    t1, 11f
    li      a5, 0
11: lw      ra, 12(sp)
    addi    sp, sp, 16
    ret
#endif
