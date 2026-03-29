#include <stdint.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>

// Trap cause codes
#define CAUSE_MISALIGNED_FETCH     0x0
#define CAUSE_FETCH_ACCESS         0x1
#define CAUSE_ILLEGAL_INSTRUCTION  0x2
#define CAUSE_BREAKPOINT           0x3
#define CAUSE_MISALIGNED_LOAD      0x4
#define CAUSE_LOAD_ACCESS          0x5
#define CAUSE_MISALIGNED_STORE     0x6
#define CAUSE_STORE_ACCESS         0x7
#define CAUSE_USER_ECALL           0x8
#define CAUSE_SUPERVISOR_ECALL     0x9
#define CAUSE_HYPERVISOR_ECALL     0xa
#define CAUSE_MACHINE_ECALL        0xb
#define CAUSE_FETCH_PAGE_FAULT     0xc
#define CAUSE_LOAD_PAGE_FAULT      0xd
#define CAUSE_STORE_PAGE_FAULT     0xf

#define UART_BASE 0x10000000
#define UART_TX 0

#define G_BUFFER_SIZE 1024

typedef volatile uint64_t spinlock_t;

extern void delay_us_multi(uint64_t us);
extern void delay_ms(uint64_t ms);
extern void print_shit(uint8_t c);
extern void spin_init(spinlock_t *lock);
extern void spin_lock(spinlock_t *lock);
extern void spin_unlock(spinlock_t *lock);
extern uint64_t syscall(uint64_t syscall_num);

typedef struct {
    uint64_t ra;   // x1
    uint64_t sp;   // x2
    uint64_t gp;   // x3
    uint64_t tp;   // x4
    uint64_t t0;   // x5
    uint64_t t1;   // x6
    uint64_t t2;   // x7
    uint64_t s0;   // x8
    uint64_t s1;   // x9
    uint64_t a0;   // x10
    uint64_t a1;   // x11
    uint64_t a2;   // x12
    uint64_t a3;   // x13
    uint64_t a4;   // x14
    uint64_t a5;   // x15
    uint64_t a6;   // x16
    uint64_t a7;   // x17
    uint64_t s2;   // x18
    uint64_t s3;   // x19
    uint64_t s4;   // x20
    uint64_t s5;   // x21
    uint64_t s6;   // x22
    uint64_t s7;   // x23
    uint64_t s8;   // x24
    uint64_t s9;   // x25
    uint64_t s10;  // x26
    uint64_t s11;  // x27
    uint64_t t3;   // x28
    uint64_t t4;   // x29
    uint64_t t5;   // x30
    uint64_t t6;   // x31
} __attribute__((packed)) trap_context_t;

// Circular buffer structure
typedef struct {
    uint8_t* buffer;        // Pointer to buffer memory
    size_t head;            // Write position
    size_t tail;            // Read position
    size_t size;            // Total buffer size
    size_t count;           // Number of items currently in buffer
    spinlock_t* lock;       // Pointer to the spinlock for this buffer
} circular_buffer_t;

// Barrier structure
typedef struct {
    atomic_uint count;           // Current count of arrived harts
    uint32_t total;              // Total number of harts to synchronize
    atomic_uint sense;           // Sense reversal for reuse
    atomic_uint sense_counter;   // Counter for sense reversal
} barrier_t;

typedef struct {
    uint64_t a;
} XorShift64State;

spinlock_t uart_lock;

barrier_t  g_init_barrier;

spinlock_t        g_buffer_lock;
uint8_t           g_buffer_data[G_BUFFER_SIZE];
circular_buffer_t g_buffer;

// The state must be initialized to non-zero
uint64_t xorshift64(XorShift64State* state) {
	uint64_t x = state->a;
	x ^= x << 13;
	x ^= x >> 7;
	x ^= x << 17;
	return state->a = x;
}

void uart_putchar(uint8_t c) {
    volatile uint8_t *uart_tx = (volatile uint8_t *)(UART_BASE + UART_TX);
    *uart_tx = c;
}

void print_uint64(uint64_t num) {
    // Handle the special case of 0
    if (num == 0) {
        uart_putchar('0');
        return;
    }
    
    // Buffer to store digits in reverse order
    char buffer[20]; // uint64_t max is 18446744073709551615 (20 digits)
    int index = 0;
    
    // Extract digits from right to left
    while (num > 0) {
        buffer[index++] = '0' + (num % 10);
        num /= 10;
    }
    
    // Print digits in reverse order
    while (index > 0) {
        uart_putchar(buffer[--index]);
    }
}

void print_int64(int64_t num) {
    // Handle negative numbers
    if (num < 0) {
        uart_putchar('-');
        // Handle the special case of INT64_MIN (-9223372036854775808)
        // Since INT64_MIN can't be negated within int64_t range, we handle it specially
        if (num == INT64_MIN) {
            // Print 9223372036854775808
            uart_putchar('9');
            num = 223372036854775808; // This is within int64_t range
        } else {
            num = -num;
        }
    }
    
    // Now print the positive number
    print_uint64((uint64_t)num);
}

void print_string(const char* str) {
    if (str == NULL) {
        const char* null_str = "(null)";
        while (*null_str) {
            uart_putchar(*null_str++);
        }
        return;
    }
    
    while (*str) {
        uart_putchar(*str++);
    }
}

// Simple printf implementation
void printf(const char* format, ...) {
    va_list args;
    va_start(args, format);

    spin_lock(&uart_lock);
    
    while (*format) {
        if (*format == '%') {
            format++; // Move past '%'
            
            switch (*format) {
                case 'd':  // Signed integer
                case 'i':  // Signed integer
                {
                    int64_t val = va_arg(args, int64_t);
                    print_int64(val);
                    break;
                }
                
                case 'u':  // Unsigned integer
                {
                    uint64_t val = va_arg(args, uint64_t);
                    print_uint64(val);
                    break;
                }
                
                case 's':  // String
                {
                    const char* str = va_arg(args, const char*);
                    print_string(str);
                    break;
                }
                
                case 'c':  // Character
                {
                    // char is promoted to int when passed through ...
                    int ch = va_arg(args, int);
                    uart_putchar((char)ch);
                    break;
                }
                
                case '%':  // Percent sign
                {
                    uart_putchar('%');
                    break;
                }
                
                default:
                    // Unknown format specifier, print as is
                    uart_putchar('%');
                    uart_putchar(*format);
                    break;
            }
        } else {
            // Regular character
            uart_putchar(*format);
        }
        
        format++;
    }

    spin_unlock(&uart_lock);
    
    va_end(args);
}

// Initialize a barrier
void barrier_init(barrier_t *barrier, uint32_t num_harts) {
    atomic_init(&barrier->count, 0);
    barrier->total = num_harts;
    atomic_init(&barrier->sense, 0);
    atomic_init(&barrier->sense_counter, 0);
}

// Simple barrier using atomic operations with sense reversal
void barrier_wait(barrier_t *barrier) {
    uint32_t my_sense = atomic_load(&barrier->sense);
    
    // Atomically increment the count
    uint32_t arrived = atomic_fetch_add(&barrier->count, 1) + 1;
    
    if (arrived == barrier->total) {
        // Last hart to arrive - reset and flip sense
        atomic_store(&barrier->count, 0);
        atomic_store(&barrier->sense, !my_sense);
        // Memory barrier to ensure all previous stores are visible
        atomic_thread_fence(memory_order_seq_cst);
    } else {
        // Wait for sense to change
        while (atomic_load(&barrier->sense) == my_sense) {
            // Busy wait with pause for RISC-V
            __asm__ volatile("nop");
        }
    }
}

// Initialize the circular buffer
void circular_buffer_init(circular_buffer_t *cb, uint8_t *buffer, size_t size, spinlock_t *lock) {
    cb->buffer = buffer;
    cb->head = 0;
    cb->tail = 0;
    cb->size = size;
    cb->count = 0;
    cb->lock = lock;
}

// Check if buffer is full
static inline bool is_full(circular_buffer_t* cb) {
    return cb->count == cb->size;
}

// Check if buffer is empty
static inline bool is_empty(circular_buffer_t* cb) {
    return cb->count == 0;
}

// Put a byte into the buffer - waits if buffer is full
void circular_buffer_put(circular_buffer_t* cb, uint8_t data) {
    while (1) {
        spin_lock(cb->lock);
        
        if (!is_full(cb)) {
            // Buffer has space, add the data
            cb->buffer[cb->head] = data;
            cb->head = (cb->head + 1) % cb->size;
            cb->count++;
            spin_unlock(cb->lock);
            break;
        }
        
        // Buffer is full, unlock and try again
        spin_unlock(cb->lock);
        
        // Wait some time before trying again
        delay_us_multi(1000);
    }
}

// Get a byte from the buffer - waits if buffer is empty
uint8_t circular_buffer_get(circular_buffer_t* cb) {
    uint8_t data;
    
    while (1) {
        spin_lock(cb->lock);
        
        if (!is_empty(cb)) {
            // Buffer has data, read it
            data = cb->buffer[cb->tail];
            cb->tail = (cb->tail + 1) % cb->size;
            cb->count--;
            spin_unlock(cb->lock);
            break;
        }
        
        // Buffer is empty, unlock and try again
        spin_unlock(cb->lock);

        // Wait some time before trying again
        delay_us_multi(1000);
    }
    
    return data;
}

// Clear the buffer (reset to empty)
void circular_buffer_clear(circular_buffer_t* cb) {
    spin_lock(cb->lock);
    cb->head = 0;
    cb->tail = 0;
    cb->count = 0;
    spin_unlock(cb->lock);
}

// C trap handler
void trap_handler_m(uint64_t cause, uint64_t epc, uint64_t mtval, trap_context_t *ctx) {
    uint64_t cause_code = cause & 0xff;
    int is_interrupt = (cause >> 63) & 1;
    
    if (is_interrupt) {
        // Handle interrupts
        //switch (cause_code) {
        //    case 1:  // Supervisor software interrupt
        //        printf("Supervisor software interrupt\n");
        //        break;
        //    case 5:  // Supervisor timer interrupt
        //        printf("Supervisor timer interrupt\n");
        //        break;
        //    case 9:  // Supervisor external interrupt
        //        printf("Supervisor external interrupt\n");
        //        break;
        //    default:
        //        printf("Unknown interrupt: cause=0x%lx\n", cause);
        //        break;
        //}
    } else {
        // Handle exceptions
        switch (cause_code) {
            //case CAUSE_MISALIGNED_FETCH:
            //    printf("Misaligned fetch at 0x%lx\n", epc);
            //    break;
            //case CAUSE_FETCH_ACCESS:
            //    printf("Fetch access fault at 0x%lx\n", epc);
            //    break;
            //case CAUSE_ILLEGAL_INSTRUCTION:
            //    printf("Illegal instruction at 0x%lx\n", epc);
            //    break;
            //case CAUSE_BREAKPOINT:
            //    printf("Breakpoint at 0x%lx\n", epc);
            //    break;
            //case CAUSE_MISALIGNED_LOAD:
            //    printf("Misaligned load at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_LOAD_ACCESS:
            //    printf("Load access fault at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_MISALIGNED_STORE:
            //    printf("Misaligned store at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_STORE_ACCESS:
            //    printf("Store access fault at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_USER_ECALL:
            //    printf("User environment call\n");
            //    break;
            //case CAUSE_SUPERVISOR_ECALL:
            //    printf("Supervisor environment call\n");
            //    break;
            case CAUSE_MACHINE_ECALL: {
                //printf("Machine environment call\n");

                if (ctx->a0 == 0) {
                    printf("syscall 0\n");
                    ctx->a0 = 11;
                } else if (ctx->a0 == 42) {
                    printf("syscall meaning of life\n");
                    ctx->a0 = 4242;
                } else {
                    printf("syscall unknown\n");
                    ctx->a0 = 666;
                }

                printf("syscall zzz\n");

                // skip ecall instruction
                asm volatile("csrw mepc, %0" : : "r" (epc + 4));

            } break;
            //case CAUSE_FETCH_PAGE_FAULT:
            //    printf("Fetch page fault at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_LOAD_PAGE_FAULT:
            //    printf("Load page fault at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            //case CAUSE_STORE_PAGE_FAULT:
            //    printf("Store page fault at 0x%lx, address=0x%lx\n", epc, mtval);
            //    break;
            default:
                printf("WATAFA???\n");
                //printf("Unknown exception: cause=0x%lx, epc=0x%lx, mtval=0x%lx\n", 
                //       cause, epc, mtval);
                break;
        }
    }
    
    // You can modify context here if needed (e.g., to handle page faults)
    // ctx->mepc += 4;  // Example: skip instruction for ecall
}

// Producer
void hart_0_thread(void) {
    for (;;) {
        //circular_buffer_put(&g_buffer, '0');
        //circular_buffer_put(&g_buffer, '0');
        //circular_buffer_put(&g_buffer, '0');
        //delay_ms(1000);

        //printf("syscall(42) = %d\n", syscall(42));
        //printf("syscall(0) = %d\n", syscall(0));
        //printf("syscall(4333) = %d\n", syscall(4333));
        //delay_ms(1000);
        //asm volatile("wfi");
    }
}

// Consumer
void hart_1_thread(void) {
    for (;;) {
        //uint8_t data = circular_buffer_get(&g_buffer);
        //printf("%c\n", data);
    }
}

void hart_2_thread(void) {
    for (;;) {
        //circular_buffer_put(&g_buffer, '2');
        //delay_ms(1500);
    }
}

int main(uint64_t mhartid) {
    // init all shared data (by hart0)
    if (mhartid == 0) {
        spin_init(&uart_lock);
        spin_init(&g_buffer_lock);
        circular_buffer_init(&g_buffer, g_buffer_data, G_BUFFER_SIZE, &g_buffer_lock);

        //syscall(42);
        asm volatile(
            "li a0, 42;"
            "ecall" ::: "a0", "memory");
    }

    barrier_wait(&g_init_barrier);

    if (mhartid == 0)
        hart_0_thread();
    else if (mhartid == 1)
        hart_1_thread();
    else if (mhartid == 2)
        hart_2_thread();
    
    printf("hello from hart %d, this hard does nothing in this test\n", mhartid);

    for(;;);

    return 0;
}
