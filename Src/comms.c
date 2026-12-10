/**
 * comms.c - Telemetry and command console on LPUART1
 * Owner: Member 3 (EXTI & UART communication)
 *
 * LPUART1 is the ST-LINK virtual COM port of the NUCLEO-L552ZE-Q:
 * PG7 = TX, PG8 = RX, 115200 baud, 8N1 (the brief's USART3 on PD8/PD9 is
 * not wired to the USB port on this board).
 *
 * TX  comms_send_*() copy the text into a software ring buffer and return at
 *     once; tx_kick() hands each waiting block to HAL_UART_Transmit_IT().
 *     The CPU never waits for the UART (115200 baud = 86.8 us per character).
 * RX  The UART ISR only stores each received byte in an RX ring buffer and
 *     re-arms the reception (ISR golden rule). comms_poll() assembles lines
 *     in the main loop and runs the commands RESET, STATUS and HELP.
 *
 * All comms_*() functions are called from the main loop only.
 */
#include "main.h"
#include "app_interfaces.h"
#include "estop.h"
#include <stdio.h>
#include <string.h>

extern UART_HandleTypeDef hlpuart1;          /* created by CubeMX in main.c */

/* ------------------------------- TX side --------------------------------- */
#define TX_SIZE     512u                      /* a power of two             */
#define TX_MASK     (TX_SIZE - 1u)

static char             s_tx_buf[TX_SIZE];
static uint16_t         s_tx_head    = 0u;    /* next free slot  (main only) */
static uint16_t         s_tx_tail    = 0u;    /* oldest unsent   (main only) */
static uint16_t         s_tx_chunk   = 0u;    /* bytes owned by the UART now */
static volatile uint8_t s_tx_busy    = 0u;    /* 1 while sending; ISR clears */
static uint32_t         s_tx_dropped = 0u;    /* messages lost: ring full    */

/* ------------------------------- RX side --------------------------------- */
#define RX_SIZE     64u                       /* a power of two             */
#define RX_MASK     (RX_SIZE - 1u)
#define LINE_MAX    16u                       /* longest command + '\0'     */

static uint8_t           s_rx_byte;           /* HAL stores each byte here  */
static volatile uint8_t  s_rx_buf[RX_SIZE];
static volatile uint8_t  s_rx_head     = 0u;  /* written by the ISR only    */
static volatile uint8_t  s_rx_tail     = 0u;  /* written by the main loop only */
static volatile uint32_t s_rx_dropped  = 0u;  /* RX ring full (ISR counts)  */
static volatile uint32_t s_uart_errors = 0u;  /* overrun / noise / framing  */

static char    s_line[LINE_MAX];              /* command being typed (main) */
static uint8_t s_line_len      = 0u;
static uint8_t s_line_too_long = 0u;

/* -------------------------------------------------------------------------- */
/*                              TX helpers                                     */
/* -------------------------------------------------------------------------- */

/* Copy ONE complete message into the TX ring. Never waits: if the message
 * does not fit, the whole message is dropped ("drop the newest", as in
 * Lab 08), so the PC never receives half a line.                            */
static void tx_write(const char *text)
{
    size_t   len   = strlen(text);
    uint16_t space = (uint16_t)((s_tx_tail - s_tx_head - 1u) & TX_MASK);
                                     /* one slot stays empty: full != empty */
    if (len > space) {
        s_tx_dropped++;                          /* count the lost message  */
        return;
    }
    while (*text != '\0') {
        s_tx_buf[s_tx_head] = *text;
        s_tx_head = (uint16_t)((s_tx_head + 1u) & TX_MASK);
        text++;
    }
}

/* If the UART is idle, give it the next contiguous block of waiting bytes. */
static void tx_kick(void)
{
    if (s_tx_busy != 0u) {
        return;                                  /* still sending: later    */
    }

    s_tx_tail  = (uint16_t)((s_tx_tail + s_tx_chunk) & TX_MASK); /* release */
    s_tx_chunk = 0u;

    if (s_tx_head == s_tx_tail) {
        return;                                  /* nothing is waiting      */
    }

    /* contiguous part: [tail, head) or [tail, end of the array) */
    s_tx_chunk = (s_tx_head > s_tx_tail) ? (uint16_t)(s_tx_head - s_tx_tail)
                                         : (uint16_t)(TX_SIZE - s_tx_tail);
    s_tx_busy = 1u;
    if (HAL_UART_Transmit_IT(&hlpuart1, (const uint8_t *)&s_tx_buf[s_tx_tail],
                             s_tx_chunk) != HAL_OK) {
        s_tx_busy  = 0u;                         /* not started: retry later */
        s_tx_chunk = 0u;
    }
}

/* -------------------------------------------------------------------------- */
/*                        UART interrupt callbacks                             */
/* -------------------------------------------------------------------------- */

/* ISR context: the whole block has been sent. */
void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == LPUART1) {
        s_tx_busy = 0u;
    }
}

/* ISR context: one byte has arrived. Store it, re-arm, return. */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == LPUART1) {
        uint8_t next = (uint8_t)((s_rx_head + 1u) & RX_MASK);

        if (next != s_rx_tail) {                 /* room in the RX ring?    */
            s_rx_buf[s_rx_head] = s_rx_byte;     /* store the byte first,   */
            s_rx_head = next;                    /* then publish it         */
        } else {
            s_rx_dropped++;                      /* ring full: drop it      */
        }
        (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);   /* re-arm   */
    }
}

/* ISR context: an overrun / framing / noise error stopped the reception. */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == LPUART1) {
        s_uart_errors++;
        (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);   /* restart  */
    }
}

/* -------------------------------------------------------------------------- */
/*                            Command console                                  */
/* -------------------------------------------------------------------------- */
static void send_status(void)
{
    char     msg[128];
    uint32_t presses;
    uint32_t uart_errors;
    uint32_t rx_lost;
    uint8_t  latched;

    /* Critical section (team macro, main loop only): take ONE consistent
     * snapshot of values that the EXTI and UART interrupts keep changing.   */
    CRITICAL_ENTER();
    presses     = estop_press_count();
    latched     = g_estop_latched;
    uart_errors = s_uart_errors;
    rx_lost     = s_rx_dropped;
    CRITICAL_EXIT();

    (void)snprintf(msg, sizeof(msg),
                   "> STATUS estop=%s presses=%lu button=%s uart_err=%lu"
                   " rx_lost=%lu tx_lost=%lu\r\n",
                   (latched != 0u) ? "LATCHED" : "clear",
                   (unsigned long)presses,
                   estop_button_is_down() ? "DOWN" : "up",
                   (unsigned long)uart_errors, (unsigned long)rx_lost,
                   (unsigned long)s_tx_dropped);
    tx_write(msg);
}

static void run_command(const char *cmd)
{
    if (strcmp(cmd, "RESET") == 0) {
        if (estop_button_is_down()) {
            /* never restart while the E-stop is still held down */
            tx_write("> RESET refused: release the E-STOP button first\r\n");
        } else {
            g_reset_request = 1u;                /* the FSM reads and clears */
            tx_write("> RESET received\r\n");
        }
    } else if (strcmp(cmd, "STATUS") == 0) {
        send_status();
    } else if (strcmp(cmd, "HELP") == 0) {
        tx_write("> commands: RESET  STATUS  HELP\r\n");
    } else {
        tx_write("> unknown command, type HELP\r\n");
    }
}

/* One received character, main-loop context. */
static void line_add_char(char c)
{
    if ((c == '\r') || (c == '\n')) {            /* Enter: line complete    */
        s_line[s_line_len] = '\0';
        if (s_line_too_long != 0u) {
            tx_write("> line too long, ignored\r\n");
        } else if (s_line_len > 0u) {
            run_command(s_line);
        } else {
            /* empty line, e.g. the LF of CR+LF: nothing to do */
        }
        s_line_len      = 0u;
        s_line_too_long = 0u;
    } else if ((c == '\b') || (c == (char)0x7F)) {   /* Backspace / Delete  */
        if (s_line_len > 0u) {
            s_line_len--;
        }
    } else if (s_line_len < (LINE_MAX - 1u)) {
        if ((c >= 'a') && (c <= 'z')) {
            c = (char)(c - 'a' + 'A');           /* "reset" works as well   */
        }
        s_line[s_line_len] = c;
        s_line_len++;
    } else {
        s_line_too_long = 1u;                    /* ignore this whole line  */
    }
}

/* -------------------------------------------------------------------------- */
/*                 Public functions (declared in app_interfaces.h)             */
/* -------------------------------------------------------------------------- */
void comms_init(void)
{
    tx_write("\r\n=== WIC3003 Smart Industrial Safety Node ===\r\n"
             "type HELP for the command list\r\n");
    (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);  /* 1 IRQ per byte */
    tx_kick();
}

/* Called on every main-loop pass: handle received bytes, keep TX moving. */
void comms_poll(void)
{
    while (s_rx_tail != s_rx_head) {             /* consumer side of the ring */
        char c = (char)s_rx_buf[s_rx_tail];

        s_rx_tail = (uint8_t)((s_rx_tail + 1u) & RX_MASK);   /* free slot   */
        line_add_char(c);
    }
    tx_kick();
}

/* Required format: [TIME_MS, STATE, GAS_PPM, FAN_SPEED_PCT, FAULT_FLAG]\r\n */
void comms_send_telemetry(uint32_t time_ms, const char *state,
                          uint16_t ppm, uint8_t fan_pct, uint8_t fault)
{
    char line[64];

    (void)snprintf(line, sizeof(line), "[%lu, %s, %u, %u, %u]\r\n",
                   (unsigned long)time_ms, (state != NULL) ? state : "?",
                   (unsigned)ppm, (unsigned)fan_pct, (unsigned)fault);
    tx_write(line);
    tx_kick();
}

/* msg may be a temporary buffer of the caller: it is copied immediately.
 * "%.77s" keeps at most 77 characters, so "\r\n" always fits in line[80]. */
void comms_send_alert(const char *msg)
{
    char line[80];

    if (msg != NULL) {
        (void)snprintf(line, sizeof(line), "%.77s\r\n", msg);
        tx_write(line);
        tx_kick();
    }
}
