#include "gps.h"
#include "LCD.h"
#include "main.h"
#include "stm32f1xx_hal_uart.h"
#include "usart.h"
#include "eeprom.h"
#include "core/display_clock.h"
#include "core/fmt.h"
#include "core/locator.h"
#include "core/nmea.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_GPS_LINE        512

char     gps_line[MAX_GPS_LINE];
char     gps_time[9]      = { '\0' };
char     gps_date[9]      = { ' ', ' ', '/', ' ', ' ', '/', ' ', ' ', '\0' };
char     gps_latitude[9]  = { '\0' };
char     gps_longitude[9] = { '\0' };
char     gps_n_s[2]       = { '\0' };
char     gps_e_w[2]       = { '\0' };
int32_t  gps_lat_e7       = 0;
int32_t  gps_lon_e7       = 0;
int32_t  gps_altitude_dm  = 0;
int32_t  gps_geoid_sep_dm = 0;
char     gps_locator[MAIDENHEAD_LEN + 1] = { '\0' };

char     gps_hdop[9]      = { '\0' };
char     gps_last_frame[9]= { '\0' };
bool     gps_last_frame_changed = false;
uint8_t  num_sats         = 0;
uint32_t gga_frames       = 0;
uint32_t gps_nmea_errors  = 0;
size_t   gps_line_len     = 0;
bool     gps_line_overflow = false;
gps_model_type  gps_model       = GPS_MODEL_UNKNOWN;
date_format     gps_date_format = DATE_FORMAT_UTC;

// Store last frame receive time
uint32_t last_frame_receive_time = 0;


#define FIFO_BUFFER_SIZE 256

typedef struct {
    uint8_t buffer[FIFO_BUFFER_SIZE];
    size_t  read;
    size_t  write;
} fifo_buffer_t;

typedef enum { FIFO_WRITE, FIFO_READ } fifo_operation;

volatile fifo_buffer_t fifo_buffer_gps  = { 0 };
volatile fifo_buffer_t fifo_buffer_comm = { 0 };

size_t fifo_next(volatile const fifo_buffer_t* fifo, fifo_operation op)
{
    if (op == FIFO_WRITE) {
        return (fifo->write + 1) % FIFO_BUFFER_SIZE;
    } else {
        return (fifo->read + 1) % FIFO_BUFFER_SIZE;
    }
}

bool fifo_write(volatile fifo_buffer_t* fifo, const uint8_t c)
{
    size_t next = fifo_next(fifo, FIFO_WRITE);
    if (next == fifo->read) {
        return false;
    }
    fifo->buffer[fifo->write] = c;
    fifo->write               = next;
    return true;
}

bool fifo_read(volatile fifo_buffer_t* fifo, uint8_t* c)
{
    if (fifo->read == fifo->write) {
        return false;
    }
    *c         = fifo->buffer[fifo->read];
    fifo->read = fifo_next(fifo, FIFO_READ);

    return true;
}

#define GPS_RX_BUFFER_SIZE  20
#define COMM_RX_BUFFER_SIZE 1

volatile uint8_t gps_it_buf[GPS_RX_BUFFER_SIZE];
volatile uint8_t comm_it_buf[COMM_RX_BUFFER_SIZE];

static void gps_start_gps_rx()
{
    if (HAL_UART_Receive_DMA(&huart3, (uint8_t*)gps_it_buf, GPS_RX_BUFFER_SIZE) != HAL_OK) {
        Error_Handler();
    }
}
static void gps_start_comm_rx()
{
    if (HAL_UART_Receive_DMA(&huart2, (uint8_t*)comm_it_buf, COMM_RX_BUFFER_SIZE) != HAL_OK) {
        Error_Handler();
    }
}

// ATGM336H set baudrate commands
static const char*	atgm336h_baudcommands[] = {
    "$PCAS01,1*1D\r\n",     // 9600bps
    "$PCAS01,2*1E\r\n",     // 19200bps
    "$PCAS01,3*1F\r\n",     // 38400bps
    "$PCAS01,4*18\r\n",     // 57600bps
    "$PCAS01,5*19\r\n"      // 115200bps
};

// ATGM336H save configuration command
const char*	atgm336h_savecommand = "$PCAS00*01\r\n";

static void gps_sendcommand(const char* cmd, size_t len)
{
    while (huart3.gState != HAL_UART_STATE_READY);
    HAL_UART_Transmit_IT(&huart3, (const uint8_t*)cmd, len);
    // wait for transfer completed
    while (huart3.gState != HAL_UART_STATE_READY);
}

int	gps_configure_module_uart(uint32_t baudrate)
{
    const char*	command = NULL;
    switch(gps_model)
    {
        case GPS_MODEL_ATGM336H:
            switch (baudrate) {
                case 9600:
                    command = atgm336h_baudcommands[0];
                    break;
                case 19200:
                    command = atgm336h_baudcommands[1];
                    break;
                case 38400:
                    command = atgm336h_baudcommands[2];
                    break;
                case 57600:
                    command = atgm336h_baudcommands[3];
                    break;
                case 115200:
                    command = atgm336h_baudcommands[4];
                    break;
                default:
                    return -1;  // error
            }
            break;
        case GPS_MODEL_NEO6M:
            // TODO
        case GPS_MODEL_NEOM9N:
            // TODO
        case GPS_MODEL_UNKNOWN:
            break;
    }

    size_t len;
    if (command != NULL) {
        len = strlen(command);
        gps_sendcommand(command, len);
    }

    return	0;
}

void gps_reconfigure_uart(uint32_t baudrate)
{
    HAL_UART_DeInit(&huart2);
    HAL_UART_DeInit(&huart3);
    // Wait for buffers to be consumed
    HAL_Delay(50);

    huart2.Instance = USART2;
    huart2.Init.BaudRate = baudrate;
    huart2.Init.WordLength = UART_WORDLENGTH_8B;
    huart2.Init.StopBits = UART_STOPBITS_1;
    huart2.Init.Parity = UART_PARITY_NONE;
    huart2.Init.Mode = UART_MODE_TX_RX;
    huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart2.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart2) != HAL_OK)
    {
      Error_Handler();
    }

    huart3.Instance = USART3;
    huart3.Init.BaudRate = baudrate;
    huart3.Init.WordLength = UART_WORDLENGTH_8B;
    huart3.Init.StopBits = UART_STOPBITS_1;
    huart3.Init.Parity = UART_PARITY_NONE;
    huart3.Init.Mode = UART_MODE_TX_RX;
    huart3.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart3.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&huart3) != HAL_OK)
    {
      Error_Handler();
    }
    // Wait Uarts to init
    HAL_Delay(50);
    gps_start_gps_rx();
    gps_start_comm_rx();
}

void gps_save_config()
{
    const char* save_command = NULL;
    switch(gps_model)
    {
        case GPS_MODEL_ATGM336H:
            // Give some time for the module to reconfigure before sending the save command
            HAL_Delay(50);
            save_command = atgm336h_savecommand;
            break;
        case GPS_MODEL_NEO6M:
            // TODO
        case GPS_MODEL_NEOM9N:
            // TODO
        case GPS_MODEL_UNKNOWN:
            break;
    }

    size_t len;
    if (save_command != NULL) {
        len = strlen(save_command);
        gps_sendcommand(save_command, len);
    }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef* huart)
{
    if (huart == &huart3) {
        for (size_t i = 0; i < GPS_RX_BUFFER_SIZE; i++) {
            fifo_write(&fifo_buffer_gps, gps_it_buf[i]);
        }
        gps_start_gps_rx();
    } else if (huart == &huart2) {
        for (size_t i = 0; i < COMM_RX_BUFFER_SIZE; i++) {
            fifo_write(&fifo_buffer_comm, comm_it_buf[i]);
        }
        gps_start_comm_rx();
    }
}

void gps_start_it()
{
    gps_start_gps_rx();
    gps_start_comm_rx();
}

static display_clock_t display_clock = { 0 };

// Two decimal digits, 0..99
static void put2(char* dst, unsigned value)
{
    dst[0] = (char)('0' + value / 10 % 10);
    dst[1] = (char)('0' + value % 10);
}

static void gps_format_date(const civil_time_t* t)
{
    const unsigned yy = (unsigned)(t->year % 100);
    unsigned       a, b, c; // displayed left to right
    char           sep;
    switch (gps_date_format) {
        case DATE_FORMAT_US:       a = t->month; b = t->day;   c = yy;     sep = '/'; break;
        case DATE_FORMAT_ISO:      a = yy;       b = t->month; c = t->day; sep = '/'; break;
        case DATE_FORMAT_ISO_DASH: a = yy;       b = t->month; c = t->day; sep = '-'; break;
        case DATE_FORMAT_UTC_DOT:  a = t->day;   b = t->month; c = yy;     sep = '.'; break;
        case DATE_FORMAT_UTC:
        default:                   a = t->day;   b = t->month; c = yy;     sep = '/'; break;
    }
    put2(gps_date, a);
    gps_date[2] = sep;
    put2(gps_date + 3, b);
    gps_date[5] = sep;
    put2(gps_date + 6, c);
    gps_date[8] = '\0';
}

// Updates gps_time/gps_date with the time to show at the next PPS
static void gps_update_clock(const nmea_time_t* t)
{
    civil_time_t local;
    bool         date_valid;
    if (!display_clock_next_pps(&display_clock, t, (int32_t)gps_time_offset * 3600, &local, &date_valid)) {
        return;
    }
    put2(gps_time, local.hour);
    gps_time[2] = ':';
    put2(gps_time + 3, local.minute);
    gps_time[5] = ':';
    put2(gps_time + 6, local.second);
    gps_time[8] = '\0';

    if (date_valid) {
        gps_format_date(&local);
    }
}

static void gps_handle_gga(const nmea_gga_t* gga)
{
    gps_update_clock(&gga->time);

    if (gga->position_valid) {
        gps_lat_e7 = gga->lat_e7;
        gps_lon_e7 = gga->lon_e7;
        fmt_deg_min(gps_latitude, sizeof(gps_latitude), gga->lat_e7);
        fmt_deg_min(gps_longitude, sizeof(gps_longitude), gga->lon_e7);
        strcpy(gps_n_s, gga->lat_e7 < 0 ? "S" : "N");
        strcpy(gps_e_w, gga->lon_e7 < 0 ? "W" : "E");
        maidenhead_locator(gga->lat_e7, gga->lon_e7, gps_locator);
    } else {
        gps_latitude[0] = gps_longitude[0] = gps_n_s[0] = gps_e_w[0] = gps_locator[0] = '\0';
    }

    num_sats = gga->num_sats;
    if (gga->hdop_valid) {
        fmt_fixed(gps_hdop, sizeof(gps_hdop), gga->hdop_centi, 2);
    } else {
        gps_hdop[0] = '\0';
    }
    gps_altitude_dm  = gga->altitude_valid ? gga->altitude_dm : 0;
    gps_geoid_sep_dm = gga->geoid_valid ? gga->geoid_sep_dm : 0;

    gga_frames++;
}

static void gps_handle_rmc(const nmea_rmc_t* rmc)
{
    display_clock_set_date(&display_clock, &rmc->date, &rmc->time);
    gps_update_clock(&rmc->time);
}

static void gps_detect_model(const char* text)
{
    gps_model_type detected;
    if (strstr(text, "AT6558F-5N")) {
        detected = GPS_MODEL_ATGM336H;
    } else if (strstr(text, "HW UBX-G")) {
        detected = GPS_MODEL_NEO6M;
    } else if (strstr(text, "HW UBX 9")) {
        detected = GPS_MODEL_NEOM9N;
    } else {
        return;
    }
    gps_model = detected;
    if (ee_storage.gps_model != gps_model) {
        ee_storage.gps_model = gps_model;
        EE_Write();
    }
}

// Called with one received line, without the trailing '\n'
void gps_parse(char* line)
{
    // Keep the start of the raw line for the debug screen ("GGA,1234")
    if (strlen(line) > sizeof(gps_last_frame) + 3) {
        strncpy(gps_last_frame, line + 3, sizeof(gps_last_frame) - 1);
        gps_last_frame[sizeof(gps_last_frame) - 1] = '\0';
        gps_last_frame_changed                     = true;
    }

    nmea_sentence_t sentence;
    if (nmea_split(line, &sentence) != NMEA_OK) {
        gps_nmea_errors++;
        return;
    }
    // Only valid sentences count as a working receiver connection
    last_frame_receive_time = HAL_GetTick();

    nmea_gga_t  gga;
    nmea_rmc_t  rmc;
    const char* text;
    if (nmea_parse_gga(&sentence, &gga)) {
        gps_handle_gga(&gga);
    } else if (nmea_parse_rmc(&sentence, &rmc)) {
        gps_handle_rmc(&rmc);
    } else if (gps_model == GPS_MODEL_UNKNOWN && (text = nmea_txt_text(&sentence)) != NULL) {
        gps_detect_model(text);
    }
}

#define	SEND_BUFFER_SIZE	FIFO_BUFFER_SIZE
uint8_t send_buf[SEND_BUFFER_SIZE];
uint8_t gps_send_buf[SEND_BUFFER_SIZE];
uint8_t comm_send_buf[SEND_BUFFER_SIZE];
size_t  send_size;

void gps_read()
{
    uint8_t c;

    // Bounded by send_buf; anything left stays in the FIFO for the next call
    send_size = 0;
    while (send_size < SEND_BUFFER_SIZE && fifo_read(&fifo_buffer_gps, &c)) {
        send_buf[send_size++] = c;
        if (c == '\n') {
            if (!gps_line_overflow) {
                gps_line[gps_line_len] = '\0';
                gps_parse(gps_line);
            }
            gps_line_len      = 0;
            gps_line_overflow = false;
        } else if (gps_line_len < MAX_GPS_LINE - 1) {
            gps_line[gps_line_len++] = c;
        } else {
            gps_line_overflow = true; // drop the rest of an over-long line
        }
    }

    if (send_size) {
        while (huart2.gState != HAL_UART_STATE_READY)
            ;
        memcpy(gps_send_buf, send_buf, send_size);
        HAL_UART_Transmit_IT(&huart2, gps_send_buf, send_size);
    }

    send_size = 0;
    while (send_size < SEND_BUFFER_SIZE && fifo_read(&fifo_buffer_comm, &c)) {
        send_buf[send_size++] = c;
    }

    if (send_size) {
        while (huart3.gState != HAL_UART_STATE_READY)
            ;
        memcpy(comm_send_buf, send_buf, send_size);
        HAL_UART_Transmit_IT(&huart3, comm_send_buf, send_size);
    }
}
