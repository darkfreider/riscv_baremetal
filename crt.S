.equ UART_BASE, 0x10000000
.equ UART_TX, 0

.equ MTIME_ADDR, 0x200BFF8
.equ MTIMECMP_BASE_ADDR, 0x2004000

.equ STACK_SIZE, 0x4000

.section .text

.globl _start
_start:
    csrw mie, zero
    csrw mip, zero

    la t0, trap_entry_m
    csrw mtvec, t0

    // enable machine software interrupts
    li t0, 0x8
    csrs mie, t0

    // Set MIE bit (Machine Interrupt Enable)
    li t0, 0x8
    csrs mstatus, t0

    csrr a0, mhartid

    la      sp, _stack_top      # Load stack top address
    li      t1, STACK_SIZE      # Stack size per hart (4KB)
    mul     t1, a0, t1          # Offset = hart_id * stack_size
    sub     sp, sp, t1          # Adjust stack pointer for this hart

    # Initialize BSS section (only hart 0 does this)
    li      t0, 0
    bne     a0, t0, skip_bss_init
    
    la      t0, _sbss
    la      t1, _ebss
bss_loop:
    beq     t0, t1, bss_done
    sw      zero, 0(t0)
    addi    t0, t0, 4
    j       bss_loop
bss_done:

    la a0, g_init_barrier
    li a1, SMP_NUM
    call barrier_init

skip_bss_init:
    fence rw, rw

    # Global barier for all harts
    la t2, init_flag
    li t1, 1
    amoadd.d t3, t1, (t2)
    li t1, SMP_NUM
wait_for_all_harts:
    ld      t3, 0(t2)                     # Load current count
    blt     t3, t1, wait_for_all_harts    # Wait until both harts ready

    # Call c main function
    csrr a0, mhartid
    call main

    wfi
    j .

# a0 - shit to print (ASCII)
.globl print_shit
print_shit:
    addi    sp, sp, -16
    sd      a0, 0(sp)
    sd      ra, 8(sp)

    la      a0, uart_lock
    call    spin_lock

    ld      t1, 0(sp)
    li      t0, UART_BASE
    sb      t1, UART_TX(t0)
    sb      t1, UART_TX(t0)
    sb      t1, UART_TX(t0)

    li      t1, '\n'
    sb      t1, UART_TX(t0)

    # Simulate some work while holding lock (optional delay)
    #li a0, 10000
    #call delay_us_multi

    la a0, uart_lock
    call spin_unlock

    ld      ra, 8(sp)
    addi    sp, sp, 16

    ret

.globl spin_init
spin_init:
    sw      zero, (a0)          # Store 0 to lock
    fence   w, rw               # Ensure initialization is visible
    ret

.globl spin_lock
spin_lock:
    li      t0, 1               # Load 1 into t0 (locked value)
1:
    lr.d    t1, (a0)            # Load-reserved word from lock address
    bnez    t1, 1b              # If already locked, spin
    sc.d    t1, t0, (a0)        # Store-conditional: try to write 1
    bnez    t1, 1b              # If store failed, retry
    ret                         # Lock acquired, return

.globl spin_unlock
spin_unlock:
    sw zero, (a0)
    fence rw, w
    ret

# Multi-hart delay using per-hart mtimecmp
.globl delay_us_multi
delay_us_multi:
    # a0 = microseconds
    li      t0, 10
    mul     a0, a0, t0              # Convert to timer ticks
    
    # Get current mtime (shared)
    li      t1, MTIME_ADDR          # mtime address (one for all harts)
    ld      t2, 0(t1)               # Read 64-bit current time
    
    # Calculate target time for this hart
    add     t2, t2, a0              # t2 = target time
    
    # Get this hart's mtimecmp address
    csrr    t0, mhartid
    li      t3, MTIMECMP_BASE_ADDR  # Base mtimecmp address for hart0
    slli    t0, t0, 3               # Each hart has 8-byte mtimecmp
    add     t3, t3, t0
    
    # Set the timer compare value
    sd      t2, 0(t3)               # Write 64-bit target
    
    # Wait for timer
delay_wait:
    ld      t4, 0(t1)               # Read current mtime
    bltu    t4, t2, delay_wait      # Wait until mtime >= target
    
    ret

# Multi-hart delay a0 is ms
.globl delay_ms
delay_ms:
    li t0, 1000
    mul a0, a0, t0
    j delay_us_multi

.globl syscall
syscall:
    ecall
    ret

.macro SAVE_CONTEXT
.irp reg_num, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    sd x\reg_num, 8*\reg_num(sp)
.endr
.endm

.macro RESTORE_CONTEXT
.irp reg_num, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    ld x\reg_num, 8*\reg_num(sp)
.endr
.endm

trap_entry_m:
    addi sp, sp, -256    # Allocate stack space for 32 registers (8*32=256)
    
    SAVE_CONTEXT
    
    # Read trap cause and status registers
    csrr a0, mcause       # First argument: trap cause
    csrr a1, mepc         # Second argument: exception program counter
    csrr a2, mtval        # Third argument: bad address/instruction
    
    # Pass stack pointer as fourth argument (register context)
    mv a3, sp
    
    # Call C trap handler
    call trap_handler_m

    RESTORE_CONTEXT
    
    addi sp, sp, 256      # Restore stack pointer
    
    # Return from trap
    mret

.section .data
.align 16
init_flag:
    .dword 0

.section .bss
.align 16
_stack_bottom:
    .space (STACK_SIZE * SMP_NUM)
_stack_top:
