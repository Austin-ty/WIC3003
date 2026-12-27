/* Member 3: LPUART1 telemetry and command console over ST-LINK VCP.
 * RX assembles bounded commands in the interrupt. Replies and formatting are
 * done in the superloop. TX is buffered and sent by HAL UART interrupts.
 */
#include "main.h"
#include "app_interfaces.h"
#include "comms.h"
#include "fsm.h"
#include "sensor.h"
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

#define RX_SIZE 16u
#define RX_MASK (RX_SIZE - 1u)
#define LINE_MAX 16u

typedef enum {
    CMD_RESET, CMD_RESET_REFUSED, CMD_STATUS, CMD_HELP, CMD_UNKNOWN, CMD_TOO_LONG
} Command;

static uint8_t s_rx_byte;
static volatile Command s_rx_queue[RX_SIZE];
static volatile uint8_t s_rx_head;
static volatile uint8_t s_rx_tail;
static volatile uint32_t s_rx_dropped;
static volatile uint32_t s_uart_errors;
static char s_line[LINE_MAX];
static uint8_t s_line_len;
static bool s_line_too_long;
static bool s_rx_corrupt;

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

static void queue_command(Command command)
{
    uint8_t next = (uint8_t)((s_rx_head + 1u) & RX_MASK);
    if (next == s_rx_tail) {
        ++s_rx_dropped;
        return;
    }

    if (command == CMD_RESET && !fsm_request_reset()) {
        command = CMD_RESET_REFUSED;
    }
    s_rx_queue[s_rx_head] = command;
    s_rx_head = next;
}

/* Submit RESET at the line terminator, so a later E-stop invalidates it
 * even if the superloop has not sent the acknowledgement yet. */
static void line_add_char(char c)
{
    if (c == '\r' || c == '\n') {
        s_line[s_line_len] = '\0';
        if (s_rx_corrupt) {
            s_rx_corrupt = false;
        } else if (s_line_too_long) {
            queue_command(CMD_TOO_LONG);
        } else if (s_line_len != 0u) {
            Command command = CMD_UNKNOWN;
            if (strcmp(s_line, "RESET") == 0) {
                command = CMD_RESET;
            } else if (strcmp(s_line, "STATUS") == 0) {
                command = CMD_STATUS;
            } else if (strcmp(s_line, "HELP") == 0) {
                command = CMD_HELP;
            }
            queue_command(command);
        }
        s_line_len = 0u;
        s_line_too_long = false;
    } else if (c == '\b' || c == 0x7F) {
        if (s_line_len > 0u) {
            --s_line_len;
        }
    } else if (s_line_len < (LINE_MAX - 1u)) {
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (c == '\0') {
            s_rx_corrupt = true;
        }
        s_line[s_line_len++] = c;
    } else {
        s_line_too_long = true;
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == LPUART1) {
        if (huart->ErrorCode == HAL_UART_ERROR_NONE) {
            line_add_char((char)s_rx_byte);
            (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);
        } else {
            s_rx_corrupt = true;
        }
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == LPUART1) {
        ++s_uart_errors;
        s_rx_corrupt = true;
        (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);
    }
}

/* -------------------------------------------------------------------------- */
/*                            Command console                                  */
/* -------------------------------------------------------------------------- */
static void send_status(void)
{
    char     msg[212];
    SensorReading reading = Sensor_GetReading();
    uint32_t pwm_ticks;
    uint32_t period_ticks;
    uint32_t presses;
    uint32_t uart_errors;
    uint32_t rx_lost;
    uint32_t primask = __get_PRIMASK();
    bool latched;
    bool button_down;

    __disable_irq();
    presses = estop_press_count();
    latched = fsm_estop_is_latched();
    button_down = estop_button_is_down();
    uart_errors = s_uart_errors;
    rx_lost = s_rx_dropped;
    pwm_ticks = TIM3->CCR1;
    period_ticks = TIM3->ARR + 1u;
    __set_PRIMASK(primask);

    (void)snprintf(msg, sizeof(msg),
                   "> STATUS estop=%s presses=%lu button=%s uart_err=%lu"
                   " rx_lost=%lu tx_lost=%lu adc_valid=%u adc_raw=%u adc_filtered=%u"
                   " pwm_ticks=%lu pwm_period_ticks=%lu\r\n",
                   latched ? "LATCHED" : "clear",
                   (unsigned long)presses,
                   button_down ? "DOWN" : "up",
                   (unsigned long)uart_errors, (unsigned long)rx_lost,
                   (unsigned long)s_tx_dropped,
                   (unsigned)reading.valid, (unsigned)reading.raw_adc,
                   (unsigned)reading.filtered_adc, (unsigned long)pwm_ticks,
                   (unsigned long)period_ticks);
    tx_write(msg);
}

static void run_command(Command command)
{
    switch (command) {
    case CMD_RESET:
        tx_write("> RESET received\r\n");
        break;
    case CMD_RESET_REFUSED:
        tx_write("> RESET refused: requires FAULT and a released E-STOP button\r\n");
        break;
    case CMD_STATUS:
        send_status();
        break;
    case CMD_HELP:
        tx_write("> commands: RESET  STATUS  HELP\r\n");
        break;
    case CMD_TOO_LONG:
        tx_write("> line too long, ignored\r\n");
        break;
    case CMD_UNKNOWN:
        tx_write("> unknown command, type HELP\r\n");
        break;
    }
}

/* -------------------------------------------------------------------------- */
/*                 Public functions (declared in app_interfaces.h)             */
/* -------------------------------------------------------------------------- */
void comms_init(void)
{
    tx_write("\r\n=== WIC3003 Smart Industrial Safety Node ===\r\n"
             "type HELP for the command list\r\n");
    HAL_NVIC_SetPriority(LPUART1_IRQn, 1, 0);
    (void)HAL_UART_Receive_IT(&hlpuart1, &s_rx_byte, 1u);
    HAL_NVIC_EnableIRQ(LPUART1_IRQn);
    tx_kick();
}

/* Called on every main-loop pass: handle received bytes, keep TX moving. */
void comms_poll(void)
{
    while (s_rx_tail != s_rx_head) {             /* consumer side of the ring */
        Command command = s_rx_queue[s_rx_tail];

        s_rx_tail = (uint8_t)((s_rx_tail + 1u) & RX_MASK);
        run_command(command);
    }
    tx_kick();
}

void comms_uart_irq(void)
{
    HAL_UART_IRQHandler(&hlpuart1);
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
