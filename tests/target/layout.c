/* Symbol sizes report actual target ABI object sizes without running firmware. */
#include "drv8874_stm32g0.h"
unsigned char size_driver[sizeof(drv8874_t)];
unsigned char size_config[sizeof(drv8874_config_t)];
unsigned char size_port[sizeof(drv8874_port_t)];
unsigned char size_adapter[sizeof(drv8874_stm32g0_adapter_t)];
unsigned char size_adapter_config[sizeof(drv8874_stm32g0_config_t)];
unsigned char size_board[sizeof(drv8874_board_t)];
unsigned char size_ipropi_calibration[sizeof(drv8874_ipropi_calibration_t)];
unsigned char size_ipropi_sample[sizeof(drv8874_ipropi_sample_t)];
