/** @file test_drv8874_core.c @brief Host tests for the portable DRV8874 core. */
/* Each named scenario executes in a fresh host process; no physical hardware is involved. */
#include "drv8874.h"
#include "../../ports/stm32/drv8874_stm32g0_pwm.h"
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    bool sleeping;
    bool fault_active;
    bool fail_inputs;
    bool fail_sleep;
    bool fail_fault_read;
    bool fail_current_read;
    bool guarded;
    bool inhibited;
    bool pending_edge;
    bool fail_inhibit;
    bool fail_take;
    bool edge_on_rearm;
    bool edge_on_raw;
    bool partial_write;
    bool reject_inputs;
    unsigned input_calls;
    unsigned sleep_calls;
    unsigned fault_reads;
    drv8874_input_command_t inputs[DRV8874_INPUT_COUNT];
    uint32_t current_ma;
    drv8874_ipropi_raw_t raw;
    drv8874_port_result_t raw_result;
    unsigned raw_reads;
} fake_port_t;

/* Capture both input commands or inject a port failure. */
static drv8874_port_result_t fake_apply(
    void *context,
    const drv8874_input_command_t *input1,
    const drv8874_input_command_t *input2)
{
    fake_port_t *const port = (fake_port_t *)context;
    port->input_calls++;
    if (port->guarded && port->inhibited &&
        (input1->kind != DRV8874_INPUT_LOW || input2->kind != DRV8874_INPUT_LOW)) {
        return DRV8874_PORT_INHIBITED;
    }
    if (port->reject_inputs) {
        return DRV8874_PORT_REJECTED;
    }
    if (port->fail_inputs) {
        if (port->partial_write) {
            port->inputs[DRV8874_INPUT_1] = *input1;
        }
        return DRV8874_PORT_ERROR;
    }
    port->inputs[DRV8874_INPUT_1] = *input1;
    port->inputs[DRV8874_INPUT_2] = *input2;
    return DRV8874_PORT_OK;
}

/* Record sleep requests or inject an I/O failure. */
static drv8874_port_result_t fake_sleep(void *context, bool sleep_requested)
{
    fake_port_t *const port = (fake_port_t *)context;
    port->sleep_calls++;
    if (port->guarded && port->inhibited && !sleep_requested) {
        return DRV8874_PORT_INHIBITED;
    }
    if (port->fail_sleep) {
        return DRV8874_PORT_ERROR;
    }
    port->sleeping = sleep_requested;
    return DRV8874_PORT_OK;
}

/* Return the simulated active-low fault state. */
static drv8874_port_result_t fake_fault(void *context, bool *active)
{
    fake_port_t *const port = (fake_port_t *)context;
    port->fault_reads++;
    if (port->fail_fault_read) {
        return DRV8874_PORT_ERROR;
    }
    *active = port->fault_active;
    return DRV8874_PORT_OK;
}

/* Supply calibrated mock current or an injected failure. */
static drv8874_port_result_t fake_current(void *context, uint32_t *current_ma)
{
    fake_port_t *const port = (fake_port_t *)context;
    if (port->fail_current_read) {
        return DRV8874_PORT_ERROR;
    }
    *current_ma = port->current_ma;
    return DRV8874_PORT_OK;
}

/* Copy a coherent ADC record or inject a provider error. */
static drv8874_port_result_t fake_raw(void *context, drv8874_ipropi_raw_t *raw)
{
    fake_port_t *port = context;
    port->raw_reads++;
    if (port->edge_on_raw) {
        port->pending_edge = true;
        port->inhibited = true;
        port->sleeping = true;
    }
    *raw = port->raw;
    return port->raw_result;
}

/* Model immediate independent gate assertion, with a possible hardware failure. */
static drv8874_port_result_t fake_force_inhibit(void *context)
{
    fake_port_t *port = context;
    port->inhibited = true;
    if (port->fail_inhibit) {
        return DRV8874_PORT_ERROR;
    }
    port->sleeping = true;
    return DRV8874_PORT_OK;
}

/* Atomically consume the simulated edge mailbox without clearing the gate. */
static drv8874_port_result_t fake_take_fault(void *context, bool *pending)
{
    fake_port_t *port = context;
    if (port->fail_take) {
        return DRV8874_PORT_ERROR;
    }
    *pending = port->pending_edge;
    port->pending_edge = false;
    return DRV8874_PORT_OK;
}

/* Simulate a falling edge caught before the owner can sample the live level. */
static void fake_capture_edge(fake_port_t *port)
{
    port->pending_edge = true;
    port->inhibited = true;
    port->sleeping = true;
}

/* A concurrent assertion wins over explicit rearm. */
static drv8874_port_result_t fake_rearm(void *context)
{
    fake_port_t *port = context;
    if (port->edge_on_rearm) {
        fake_capture_edge(port);
    }
    if (port->pending_edge || port->fault_active || !port->sleeping) {
        return DRV8874_PORT_INHIBITED;
    }
    port->inhibited = false;
    return DRV8874_PORT_OK;
}

/* Construct the PH/EN fixture with the fake hardware port. */
static drv8874_config_t ph_en_config(fake_port_t *port)
{
    drv8874_config_t cfg = {0};
    cfg.port.context = port;
    cfg.port.capabilities = DRV8874_CAP_PWM_IN1 |
        DRV8874_CAP_SLEEP_CONTROL | DRV8874_CAP_FAULT_READ;
    cfg.port.apply_inputs = fake_apply;
    cfg.port.set_sleep = fake_sleep;
    cfg.port.read_fault = fake_fault;
    cfg.control_mode = DRV8874_CONTROL_PH_EN;
    cfg.imode = DRV8874_IMODE_GND;
    cfg.initial_action = DRV8874_SAFE_SLEEP;
    cfg.fault_action = DRV8874_SAFE_SLEEP;
    cfg.fault_policy = DRV8874_FAULT_LATCH_MANUAL;
    cfg.wake_delay_us = 1000U;
    cfg.recovery_delay_us = 1000U;
    return cfg;
}

/* Enable the independently guarded mock port. */
static drv8874_config_t guarded_config(fake_port_t *port)
{
    drv8874_config_t cfg = ph_en_config(port);
    port->guarded = true;
    cfg.port.capabilities |= DRV8874_CAP_FAULT_GUARD;
    cfg.port.force_inhibit = fake_force_inhibit;
    cfg.port.take_fault = fake_take_fault;
    cfg.port.rearm = fake_rearm;
    return cfg;
}

/* Assert the software and mock port agree on the sleep-safe state. */
static void check_sleep_safe(const drv8874_t *driver, const fake_port_t *port)
{
    drv8874_snapshot_t snap;
    assert(drv8874_get_snapshot(driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_SLEEPING);
    assert(snap.commanded_duty == 0U);
    assert(port->sleeping);
    assert(port->inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_LOW);
    assert(port->inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
    assert(port->inputs[DRV8874_INPUT_1].duty == 0U);
    assert(port->inputs[DRV8874_INPUT_2].duty == 0U);
}

/* Initialize a fresh instance with the default mock configuration. */
static void init_clean(drv8874_t *driver, fake_port_t *port)
{
    const drv8874_config_t cfg = ph_en_config(port);
    assert(drv8874_init(driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(driver, port);
}

/* Advance the fixture through its non-blocking wake deadline. */
static void wake_ready(drv8874_t *driver)
{
    if ((driver->config.port.capabilities & DRV8874_CAP_FAULT_GUARD) != 0U) {
        assert(drv8874_clear_fault_latch(driver) == DRV8874_RESULT_OK);
    }
    assert(drv8874_wake(driver, 0U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(driver, 1999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(driver, 2000U) == DRV8874_RESULT_OK);
}

/* Prepare a running fixture with an observed and latched fault. */
static void start_latched_fault(drv8874_t *driver, fake_port_t *port)
{
    init_clean(driver, port);
    wake_ready(driver);
    assert(drv8874_drive(driver, DRV8874_DIRECTION_FORWARD, 2500U)
           == DRV8874_RESULT_OK);
    port->fault_active = true;
    assert(drv8874_poll_fault(driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(port->sleeping);
    assert(port->inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_LOW);
    assert(port->inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
    assert(driver->runtime_state == DRV8874_STATE_FAULT);
    assert(driver->commanded_duty == 0U);
    assert(driver->fault_latched);
}

/* Verify initialization guards and instance ownership. */
static void test_init_guards(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_diagnostics_t diag;
    const drv8874_config_t cfg = ph_en_config(&port);

    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_init(NULL, &cfg) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_init(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.init_failure_count == 1U);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_ALREADY_INITIALIZED);
    assert(drv8874_get_snapshot(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_capabilities(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_schedule(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
}

/* Reject incompatible configuration and capability combinations. */
static void test_bad_configs(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);

    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_PWM_IN1;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    cfg = ph_en_config(&port);
    cfg.port.read_fault = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = ph_en_config(&port);
    cfg.initial_action = DRV8874_SAFE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = ph_en_config(&port);
    cfg.wake_delay_us = UINT32_C(0x80000000);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_MODE_COUNT;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = ph_en_config(&port);
    cfg.port.capabilities |= UINT32_C(0x80000000);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg = ph_en_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Exercise initialization failures from the hardware port. */
static void test_init_port_failures(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_diagnostics_t diag;
    const drv8874_config_t cfg = ph_en_config(&port);

    port.fail_sleep = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.init_failure_count == 1U);
    assert(diag.io_error_count >= 1U);
    port.fail_sleep = false;
    port.fail_fault_read = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
    port.fail_fault_read = false;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Exercise wake, directional drive and explicit stop operations. */
static void test_wake_drive_stop(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_schedule_t schedule;
    drv8874_events_t events;
    init_clean(&driver, &port);

    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_ACCEPTED);
    assert(port.sleeping);
    assert(drv8874_service(&driver, 999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(port.sleeping);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(!port.sleeping);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(schedule.deadline_valid && schedule.next_deadline_us == 2000U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2500U)
           == DRV8874_RESULT_INVALID_STATE);
    assert(drv8874_service(&driver, 1999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 2000U) == DRV8874_RESULT_OK);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2500U)
           == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_PWM);
    assert(port.inputs[DRV8874_INPUT_1].duty == 2500U);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_HIGH);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 2000U)
           == DRV8874_RESULT_INVALID_STATE);
    assert(drv8874_brake(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 2000U)
           == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_DRIVING);
    assert(snap.commanded_duty == 2000U);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(!schedule.deadline_valid);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_WAKE_COMPLETED) != 0U);
    assert(drv8874_take_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_STATE_CHANGED) != 0U);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert(events == DRV8874_EVENT_NONE);
}

/* Verify error propagation for rejected hardware commands. */
static void test_command_port_errors(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_diagnostics_t diag;
    init_clean(&driver, &port);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 0U)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 10001U)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_COUNT, 2000U)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(drv8874_coast(&driver) == DRV8874_RESULT_UNSUPPORTED);

    port.fail_inputs = true;
    port.partial_write = true;
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U)
           == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT && snap.fault_latched);
    assert(snap.output_uncertain && port.sleeping);
    port.fail_inputs = false;
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U)
           == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(!snap.output_uncertain && !snap.fault_latched);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count >= 2U);
}

/* Exercise latched fault recovery without automatic motion restart. */
static void test_fault_and_manual_recovery(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_diagnostics_t diag;
    drv8874_schedule_t schedule;
    start_latched_fault(&driver, &port);
    assert(drv8874_poll_fault(&driver, 3001U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.fault_assertion_count == 1U);
    assert(diag.last_fault_time_valid && diag.last_fault_time_us == 3000U);

    port.fault_active = false;
    assert(drv8874_poll_fault(&driver, 3500U) == DRV8874_RESULT_OK);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(!snap.fault_active && snap.fault_latched);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_INVALID_STATE);
    assert(drv8874_request_recovery(&driver, 4000U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(schedule.deadline_valid && schedule.next_deadline_us == 5000U);
    assert(drv8874_service(&driver, 4999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 5000U) == DRV8874_RESULT_OK);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_SLEEPING && snap.fault_latched);
    assert(drv8874_wake(&driver, 5100U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_wake(&driver, 5200U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.recovery_attempt_count == 1U && diag.recovery_success_count == 1U);
}

/* Reject recovery when a fault reasserts. */
static void test_recovery_fault_reasserted(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    start_latched_fault(&driver, &port);
    port.fault_active = false;
    assert(drv8874_request_recovery(&driver, 4000U) == DRV8874_RESULT_ACCEPTED);
    port.fault_active = true;
    assert(drv8874_service(&driver, 5000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(snap.fault_active && snap.fault_latched);
    assert(snap.commanded_duty == 0U);
    assert(!driver.deadline_valid);
    assert(port.sleeping);
}

/* Exercise hardware I/O failures during recovery. */
static void test_recovery_io_failures(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_diagnostics_t diag;
    start_latched_fault(&driver, &port);
    port.fault_active = false;
    assert(drv8874_request_recovery(&driver, 4000U) == DRV8874_RESULT_ACCEPTED);
    port.fail_fault_read = true;
    assert(drv8874_service(&driver, 5000U) == DRV8874_RESULT_IO_ERROR);
    assert(driver.runtime_state == DRV8874_STATE_FAULT);
    assert(driver.fault_latched && !driver.deadline_valid);
    port.fail_fault_read = false;
    assert(drv8874_request_recovery(&driver, 6000U) == DRV8874_RESULT_ACCEPTED);
    port.fail_sleep = true;
    assert(drv8874_service(&driver, 7000U) == DRV8874_RESULT_IO_ERROR);
    assert(driver.runtime_state == DRV8874_STATE_FAULT);
    assert(driver.fault_latched && !driver.deadline_valid);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count >= 2U);
    assert(diag.recovery_success_count == 0U);
}

/* Verify fault handling while the device is sleeping. */
static void test_fault_while_sleeping(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    init_clean(&driver, &port);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 1000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_SLEEPING);
    assert(snap.fault_active && snap.fault_latched);
    assert(drv8874_wake(&driver, 1100U) == DRV8874_RESULT_FAULT_ACTIVE);
    port.fault_active = false;
    assert(drv8874_poll_fault(&driver, 1200U) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Verify wake deadlines across the uint32_t counter wrap. */
static void test_wake_wraparound(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_schedule_t schedule;
    init_clean(&driver, &port);
    assert(drv8874_wake(&driver, UINT32_MAX - 1499U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, UINT32_MAX - 500U) == DRV8874_RESULT_IN_PROGRESS);
    assert(port.sleeping);
    assert(drv8874_service(&driver, UINT32_MAX - 499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, UINT32_MAX - 499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(schedule.deadline_valid && schedule.next_deadline_us == 500U);
    assert(drv8874_service(&driver, 499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 500U) == DRV8874_RESULT_OK);
    assert(driver.runtime_state == DRV8874_STATE_IDLE_BRAKE);
}

/* Exercise PWM-mode command mapping. */
static void test_pwm_mode(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.port.capabilities = DRV8874_CAP_PWM_IN1 | DRV8874_CAP_PWM_IN2 |
        DRV8874_CAP_FAULT_READ;
    cfg.port.set_sleep = NULL;
    cfg.control_mode = DRV8874_CONTROL_PWM;
    cfg.initial_action = DRV8874_SAFE_COAST;
    cfg.fault_action = DRV8874_SAFE_COAST;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(driver.runtime_state == DRV8874_STATE_IDLE_COAST);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1500U)
           == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_PWM);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
    assert(drv8874_brake(&driver) == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_HIGH);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_HIGH);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 1500U)
           == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_LOW);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_PWM);
    assert(drv8874_coast(&driver) == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_LOW);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 1000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.fault_latched && driver.runtime_state == DRV8874_STATE_FAULT);
}

/* Exercise independent half-bridge command mapping. */
static void test_independent_mode(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_half_bridge_command_t command = {DRV8874_HALF_BRIDGE_PWM, 3000U};
    cfg.port.capabilities = DRV8874_CAP_PWM_IN2 | DRV8874_CAP_FAULT_READ;
    cfg.port.set_sleep = NULL;
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    cfg.initial_action = DRV8874_SAFE_INPUTS_LOW;
    cfg.fault_action = DRV8874_SAFE_INPUTS_LOW;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(driver.runtime_state == DRV8874_STATE_INDEPENDENT);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_1, &command)
           == DRV8874_RESULT_UNSUPPORTED);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_2, &command)
           == DRV8874_RESULT_OK);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_PWM);
    assert(port.inputs[DRV8874_INPUT_2].duty == 3000U);
    assert(drv8874_brake(&driver) == DRV8874_RESULT_UNSUPPORTED);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1000U)
           == DRV8874_RESULT_UNSUPPORTED);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 2000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.runtime_state == DRV8874_STATE_FAULT);
    assert(port.inputs[DRV8874_INPUT_1].kind == DRV8874_INPUT_LOW);
    assert(port.inputs[DRV8874_INPUT_2].kind == DRV8874_INPUT_LOW);
}

/* Verify current reporting and event consumption. */
static void test_current_and_events(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_diagnostics_t diag;
    drv8874_events_t events;
    uint32_t current_ma = 0U;
    cfg.port.capabilities |= DRV8874_CAP_CURRENT_READ;
    cfg.port.read_current_ma = fake_current;
    port.current_ma = 123U;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_read_current_ma(&driver, &current_ma) == DRV8874_RESULT_OK);
    assert(current_ma == 123U);
    port.fail_current_read = true;
    assert(drv8874_read_current_ma(&driver, &current_ma) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_IO_ERROR) != 0U);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count == 1U);
    assert(drv8874_reset_diagnostics(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count == 0U);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_IO_ERROR) != 0U);
}


/* Initial nFAULT-low must never produce a clean, motion-ready instance. */
static void test_init_active_fault(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_diagnostics_t diag;
    const drv8874_config_t cfg = ph_en_config(&port);
    port.fault_active = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(snap.fault_active && snap.fault_latched);
    assert(snap.commanded_duty == 0U && port.sleeping);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.fault_assertion_count == 1U);
    assert(!diag.last_fault_time_valid);
    assert(drv8874_wake(&driver, 500U) == DRV8874_RESULT_INVALID_STATE);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_FAULT_ACTIVE);
    port.fault_active = false;
    assert(drv8874_request_recovery(&driver, 1000U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 2000U) == DRV8874_RESULT_OK);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_SLEEPING && snap.fault_latched);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Exercise the sleep callback failure during wake. */
static void test_wake_sleep_callback_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_schedule_t schedule;
    drv8874_events_t events;
    init_clean(&driver, &port);
    port.fail_sleep = true;
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IO_ERROR);
    assert(driver.runtime_state == DRV8874_STATE_FAULT && driver.fault_latched);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(!schedule.deadline_valid && port.sleeping);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_IO_ERROR) != 0U);
    port.fail_sleep = false;
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_wake(&driver, 2000U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(!schedule.deadline_valid);
}

/* Verify the observed fault remains visible on safe-action failure. */
static void test_fault_action_callback_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_diagnostics_t diag;
    init_clean(&driver, &port);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U)
           == DRV8874_RESULT_OK);
    port.fail_inputs = true;
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 3000U) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(snap.fault_active && snap.fault_latched);
    assert(port.sleeping);
    /* A failed apply_inputs does not prove both physical inputs are low.
     * The snapshot's old commanded duty is deliberately left observable. */
    assert(snap.commanded_duty == 2000U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1000U)
           == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count >= 1U);
    port.fail_inputs = false;
    port.fault_active = false;
    assert(drv8874_poll_fault(&driver, 4000U) == DRV8874_RESULT_OK);
    assert(snap.fault_latched);
}

/* Exercise safe-input application failure during recovery. */
static void test_recovery_safe_inputs_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    start_latched_fault(&driver, &port);
    port.fault_active = false;
    assert(drv8874_request_recovery(&driver, 4000U) == DRV8874_RESULT_ACCEPTED);
    port.fail_inputs = true;
    assert(drv8874_service(&driver, 5000U) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(snap.fault_latched && snap.commanded_duty == 0U);
    assert(!driver.deadline_valid);
    assert(port.sleeping);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_INVALID_STATE);
}

/* Reject unavailable current reads and invalid getter arguments. */
static void test_current_unsupported_and_null_getters(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_events_t events;
    drv8874_schedule_t schedule;
    drv8874_diagnostics_t diag;
    drv8874_capabilities_t capabilities;
    uint32_t current_ma = 0U;
    init_clean(&driver, &port);
    assert(drv8874_read_current_ma(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_read_current_ma(&driver, &current_ma)
           == DRV8874_RESULT_UNSUPPORTED);
    assert(drv8874_peek_events(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_take_events(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_diagnostics(&driver, NULL) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_diagnostics(NULL, &diag) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_get_capabilities(&driver, &capabilities) == DRV8874_RESULT_OK);
    assert(capabilities == (DRV8874_CAP_PWM_IN1 |
                            DRV8874_CAP_SLEEP_CONTROL |
                            DRV8874_CAP_FAULT_READ));
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(!schedule.deadline_valid);
    port.fail_fault_read = true;
    assert(drv8874_poll_fault(&driver, 3000U) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_OK);
    assert((events & DRV8874_EVENT_IO_ERROR) != 0U);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count >= 1U);
    assert(drv8874_reset_diagnostics(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.io_error_count == 0U);
}

/* Reject invalid half-bridge commands and propagate port errors. */
static void test_independent_argument_and_port_errors(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_half_bridge_command_t cmd = {DRV8874_HALF_BRIDGE_PWM, 3000U};
    cfg.port.capabilities = DRV8874_CAP_PWM_IN2 | DRV8874_CAP_FAULT_READ;
    cfg.port.set_sleep = NULL;
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    cfg.initial_action = DRV8874_SAFE_INPUTS_LOW;
    cfg.fault_action = DRV8874_SAFE_INPUTS_LOW;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_1, NULL)
           == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_COUNT, &cmd)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    cmd.kind = DRV8874_HALF_BRIDGE_COMMAND_KIND_COUNT;
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_2, &cmd)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    cmd.kind = DRV8874_HALF_BRIDGE_PWM;
    cmd.duty = 10001U;
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_2, &cmd)
           == DRV8874_RESULT_INVALID_ARGUMENT);
    cmd.kind = DRV8874_HALF_BRIDGE_LOW_SIDE_ON;
    cmd.duty = 0U;
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_1, &cmd)
           == DRV8874_RESULT_OK);
    cmd.kind = DRV8874_HALF_BRIDGE_HIGH_SIDE_ON;
    port.fail_inputs = true;
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_2, &cmd)
           == DRV8874_RESULT_IO_ERROR);
    port.fail_inputs = false;
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_2, &cmd)
           == DRV8874_RESULT_FAULT_ACTIVE);
}

/* Exercise a valid deadline equal to zero after counter wrap. */
static void test_zero_deadline(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.wake_delay_us = 0U;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.wake_delay_us = 999U;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.wake_delay_us = DRV8874_WAKE_MIN_US;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_wake(&driver, UINT32_MAX - 1999U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, UINT32_MAX - 999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, UINT32_MAX - 999U) == DRV8874_RESULT_IN_PROGRESS);
    assert(driver.deadline_valid && driver.next_deadline_us == 0U);
    assert(drv8874_service(&driver, UINT32_MAX) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 0U) == DRV8874_RESULT_OK);
    assert(driver.runtime_state == DRV8874_STATE_IDLE_BRAKE);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
    assert(drv8874_request_recovery(&driver, 1U)
           == DRV8874_RESULT_INVALID_STATE);
}

/* Document the limitation of faults that are never sampled. */
static void test_unsampled_short_fault(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    init_clean(&driver, &port);
    wake_ready(&driver);
    /* A pulse wholly between software samples is not observable through
     * this polling-only portable API. This is a characterization test,
     * NOT proof that transient electrical faults are detected. */
    port.fault_active = true;
    port.fault_active = false;
    assert(drv8874_poll_fault(&driver, 2500U) == DRV8874_RESULT_OK);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(!snap.fault_active && !snap.fault_latched);
    assert(snap.state == DRV8874_STATE_IDLE_BRAKE);
}

/* Reject additional invalid mode combinations. */
static void test_more_invalid_config_modes(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_SLEEP_CONTROL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.port.set_sleep = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_PWM;
    cfg.port.set_sleep = NULL;
    cfg.port.capabilities = DRV8874_CAP_PWM_IN1 | DRV8874_CAP_FAULT_READ;
    cfg.initial_action = DRV8874_SAFE_COAST;
    cfg.fault_action = DRV8874_SAFE_COAST;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    cfg.port.set_sleep = NULL;
    cfg.port.capabilities = DRV8874_CAP_PWM_IN1 | DRV8874_CAP_FAULT_READ;
    cfg.initial_action = DRV8874_SAFE_BRAKE;
    cfg.fault_action = DRV8874_SAFE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    cfg = ph_en_config(&port);
    cfg.fault_policy = DRV8874_FAULT_MONITOR_DISABLED;
    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_FAULT_READ;
    cfg.port.read_fault = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
    assert(drv8874_poll_fault(&driver, 1000U) == DRV8874_RESULT_UNSUPPORTED);
}


/* Validation matrix: every failed init must keep the driver uninitialized
 * and must not invoke a potentially dangerous wake/drive operation. */
static void test_config_validation_matrix(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg;
    drv8874_diagnostics_t diag;

    cfg = ph_en_config(&port);
    cfg.port.apply_inputs = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.recovery_delay_us = UINT32_C(0x80000000);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_FAULT_READ;
    cfg.port.read_fault = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);

    cfg = ph_en_config(&port);
    cfg.port.read_current_ma = fake_current;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.port.capabilities |= DRV8874_CAP_CURRENT_READ;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.fault_action = DRV8874_SAFE_COAST;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.fault_action = DRV8874_SAFE_ACTION_COUNT;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.fault_policy = DRV8874_FAULT_POLICY_COUNT;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);

    cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    cfg.port.set_sleep = NULL;
    cfg.port.capabilities = DRV8874_CAP_FAULT_READ;
    cfg.initial_action = DRV8874_SAFE_BRAKE;
    cfg.fault_action = DRV8874_SAFE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);

    cfg = ph_en_config(&port);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.init_failure_count == 9U);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(port.sleep_calls == 0U);
    assert(port.input_calls == 0U);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Exercise inconsistent instance state and lifecycle guards. */
static void test_instance_guard_matrix(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snapshot;
    drv8874_schedule_t schedule;
    drv8874_events_t events;
    drv8874_capabilities_t caps;

    assert(drv8874_get_snapshot(NULL, &snapshot) == DRV8874_RESULT_NULL_ARGUMENT);
    assert(drv8874_peek_events(&driver, &events) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_take_events(&driver, &events) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_get_capabilities(&driver, &caps) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_service(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_NOT_INITIALIZED);
    assert(drv8874_poll_fault(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);

    init_clean(&driver, &port);
    driver.runtime_state = DRV8874_STATE_COUNT;
    assert(drv8874_get_snapshot(&driver, &snapshot) == DRV8874_RESULT_INVALID_STATE);
    driver.runtime_state = DRV8874_STATE_SLEEPING;

    driver.deadline_valid = true;
    assert(drv8874_get_snapshot(&driver, &snapshot) == DRV8874_RESULT_INVALID_STATE);
    driver.deadline_valid = false;

    assert(drv8874_get_snapshot(&driver, &snapshot) == DRV8874_RESULT_OK);
    check_sleep_safe(&driver, &port);
}

/* Recovery must reject a still-asserted physical fault, not merely retain
 * the software latch. This assertion also guards the mutation gate. */
static void test_recovery_rejects_active_fault(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_snapshot_t snap;
    drv8874_schedule_t schedule;
    drv8874_diagnostics_t diag;
    start_latched_fault(&driver, &port);
    assert(port.fault_active);
    assert(drv8874_request_recovery(&driver, 4000U) ==
           DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.state == DRV8874_STATE_FAULT);
    assert(snap.fault_active && snap.fault_latched);
    assert(snap.commanded_duty == 0U);
    assert(drv8874_get_schedule(&driver, &schedule) == DRV8874_RESULT_OK);
    assert(!schedule.deadline_valid);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.recovery_attempt_count == 0U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1000U) ==
           DRV8874_RESULT_FAULT_ACTIVE);
    assert(port.sleeping);
}

/* A valid always-awake configuration cannot dereference a missing nSLEEP callback. */
static void test_sleep_without_capability(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    unsigned int input_calls;
    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_SLEEP_CONTROL;
    cfg.port.set_sleep = NULL;
    cfg.initial_action = DRV8874_SAFE_BRAKE;
    cfg.fault_action = DRV8874_SAFE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    input_calls = port.input_calls;
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_UNSUPPORTED);
    assert(port.input_calls == input_calls && port.sleep_calls == 0U);
    assert(driver.runtime_state == DRV8874_STATE_IDLE_BRAKE);
}

/* Anchor the high guard after release, not to the pre-callback timestamp. */
static void test_wake_delayed_anchor(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    init_clean(&driver, &port);
    assert(drv8874_wake(&driver, 100U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 1099U) == DRV8874_RESULT_IN_PROGRESS);
    assert(port.sleeping);
    assert(drv8874_service(&driver, 2000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(!port.sleeping);
    assert(drv8874_service(&driver, 2500U) == DRV8874_RESULT_IN_PROGRESS);
    assert(driver.next_deadline_us == 3500U);
    assert(drv8874_service(&driver, 3499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 3500U) == DRV8874_RESULT_OK);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_wake(&driver, 3501U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 4500U) == DRV8874_RESULT_IN_PROGRESS);
    assert(port.sleeping);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_service(&driver, 4501U) == DRV8874_RESULT_OK);
    assert(port.sleeping);
}

/* A fault first observed at the wake deadline must not publish readiness. */
static void test_wake_fault_sample(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    init_clean(&driver, &port);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    port.fault_active = true;
    assert(drv8874_service(&driver, 2000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.runtime_state == DRV8874_STATE_FAULT && driver.fault_latched);
    assert(!driver.deadline_valid && port.sleeping);
    assert((driver.pending_events & DRV8874_EVENT_WAKE_COMPLETED) == 0U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1000U) ==
           DRV8874_RESULT_FAULT_ACTIVE);
}

/* An unreadable nFAULT at wake completion must keep the driver inhibited. */
static void test_wake_fault_read_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    init_clean(&driver, &port);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 1000U) == DRV8874_RESULT_IN_PROGRESS);
    port.fail_fault_read = true;
    assert(drv8874_service(&driver, 2000U) == DRV8874_RESULT_IO_ERROR);
    assert(driver.runtime_state == DRV8874_STATE_FAULT && driver.fault_latched);
    assert(!driver.deadline_valid && port.sleeping);
    assert((driver.pending_events & DRV8874_EVENT_WAKE_COMPLETED) == 0U);
}

/* Clearing the latch needs a fresh sample, even if the cached level was healthy. */
static void test_clear_latch_fresh_sample(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    init_clean(&driver, &port);
    port.fault_active = true;
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.fault_active && driver.fault_latched);
    assert(!driver.diagnostics.last_fault_time_valid);
    port.fault_active = false;
    port.fail_fault_read = true;
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_IO_ERROR);
    assert(driver.fault_latched);
    port.fail_fault_read = false;
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(!driver.fault_active && !driver.fault_latched && port.sleeping);
}

/* A pulse which ends before owner service remains observable and inhibits output. */
static void test_guarded_short_pulse(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U) == DRV8874_RESULT_OK);
    fake_capture_edge(&port);
    assert(!port.fault_active && port.sleeping && port.inhibited);
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.fault_latched && !driver.fault_active);
    assert(driver.diagnostics.fault_assertion_count == 1U);
    assert(!port.pending_edge && port.inhibited);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(!port.inhibited && port.sleeping);
}

/* An edge before a new command wins at the port, even before service. */
static void test_guarded_command_race(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    fake_capture_edge(&port);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U) ==
           DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.fault_latched && port.sleeping && port.inhibited);
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
}

/* Pending fault and rearm are serialized by the port, not by the core. */
static void test_guarded_rearm_race(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    fake_capture_edge(&port);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    port.edge_on_rearm = true;
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(port.inhibited && driver.fault_latched);
    assert(drv8874_wake(&driver, 1000U) == DRV8874_RESULT_FAULT_ACTIVE);
}

/* Report unknown output state if both the transaction and inhibit fail. */
static void test_guarded_inhibit_failure(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    port.fail_inputs = true;
    port.partial_write = true;
    port.fail_inhibit = true;
    port.fail_sleep = true;
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2000U) ==
           DRV8874_RESULT_IO_ERROR);
    assert(driver.fault_latched && driver.output_uncertain);
    assert((driver.pending_events & DRV8874_EVENT_INHIBIT_ERROR) != 0U);
    assert(drv8874_wake(&driver, 3000U) == DRV8874_RESULT_INVALID_STATE);
}

/* An unreadable edge mailbox inhibits commands instead of losing fault evidence. */
static void test_guarded_mailbox_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    port.fail_take = true;
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_IO_ERROR);
    assert(driver.fault_latched && port.inhibited && port.sleeping);
}

/* Reject partially advertised guard contracts before touching hardware. */
static void test_guard_config(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = guarded_config(&port);
    cfg.port.rearm = NULL;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(port.input_calls == 0U && port.sleep_calls == 0U);
}

/* All strap combinations are decoded independently of current sensing or wiring. */
static void test_imode_matrix(void)
{
    const drv8874_imode_t straps[] = {
        DRV8874_IMODE_GND, DRV8874_IMODE_20K, DRV8874_IMODE_62K, DRV8874_IMODE_HIZ
    };
    unsigned int i;
    for (i = 0U; i < sizeof(straps) / sizeof(straps[0]); ++i) {
        fake_port_t port = {0};
        drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
        drv8874_config_t cfg = ph_en_config(&port);
        drv8874_imode_info_t info;
        cfg.imode = straps[i];
        assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
        assert(drv8874_get_imode_info(&driver, &info) == DRV8874_RESULT_OK);
        assert(info.imode == straps[i]);
        assert(info.chopping == ((i == 1U || i == 2U) ?
            DRV8874_CHOPPING_CBC : DRV8874_CHOPPING_FIXED_OFF_TIME));
        assert(info.ocp_response == (i >= 2U ? DRV8874_OCP_LATCHED_OFF :
            DRV8874_OCP_AUTO_RETRY));
        assert(info.nfault_reports_chopping == (i == 1U || i == 2U));
        wake_ready(&driver);
        assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, DRV8874_DUTY_MAX) ==
            ((i == 1U || i == 2U) ? DRV8874_RESULT_UNSUPPORTED : DRV8874_RESULT_OK));
        assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 9999U) ==
               DRV8874_RESULT_OK);
    }
}

/* Unknown straps are rejected before any hardware callbacks. */
static void test_imode_invalid(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.imode = DRV8874_IMODE_UNSPECIFIED;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.imode = DRV8874_IMODE_COUNT;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(port.sleep_calls == 0U && port.input_calls == 0U);
}

/* Independent mode disables chopping even with a CBC strap. */
static void test_imode_independent(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_imode_info_t info;
    drv8874_half_bridge_command_t cmd = {DRV8874_HALF_BRIDGE_PWM, DRV8874_DUTY_MAX};
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    cfg.imode = DRV8874_IMODE_62K;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_get_imode_info(&driver, &info) == DRV8874_RESULT_OK);
    assert(info.chopping == DRV8874_CHOPPING_DISABLED && !info.nfault_reports_chopping);
    assert(info.ocp_response == DRV8874_OCP_LATCHED_OFF);
    wake_ready(&driver);
    assert(drv8874_set_half_bridge(&driver, DRV8874_HALF_BRIDGE_1, &cmd) ==
           DRV8874_RESULT_OK);
}

/* CBC nFAULT remains ambiguous: the conservative manual policy latches it. */
static void test_cbc_conservative_fault(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = guarded_config(&port);
    cfg.imode = DRV8874_IMODE_20K;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    fake_capture_edge(&port);
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.fault_latched && port.inhibited && port.sleeping);
}

/* Exercise explicit latched-off reset with a delayed post-callback timestamp. */
static void test_latched_reset(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = guarded_config(&port);
    cfg.imode = DRV8874_IMODE_HIZ;
    cfg.recovery_delay_us = 0U;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_request_recovery(&driver, 4000U) == DRV8874_RESULT_ACCEPTED);
    assert(driver.runtime_state == DRV8874_STATE_RESET_ANCHOR && port.sleeping);
    assert(drv8874_service(&driver, 4500U) == DRV8874_RESULT_IN_PROGRESS);
    assert(driver.next_deadline_us == 5500U);
    assert(drv8874_service(&driver, 5499U) == DRV8874_RESULT_IN_PROGRESS);
    port.fault_active = false;
    assert(drv8874_service(&driver, 5500U) == DRV8874_RESULT_OK);
    assert(driver.runtime_state == DRV8874_STATE_SLEEPING && driver.fault_latched);
    assert(port.inhibited && port.sleeping);
    assert(drv8874_wake(&driver, 5501U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    assert(port.sleeping && !port.inhibited);
}

/* A persistent fault after sleep reset must not release nSLEEP or the latch. */
static void test_latched_reset_persistent(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.imode = DRV8874_IMODE_62K;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_request_recovery(&driver, UINT32_MAX - 499U) ==
           DRV8874_RESULT_ACCEPTED);
    assert(drv8874_service(&driver, UINT32_MAX - 499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(driver.next_deadline_us == 500U);
    assert(drv8874_service(&driver, 499U) == DRV8874_RESULT_IN_PROGRESS);
    assert(drv8874_service(&driver, 500U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.runtime_state == DRV8874_STATE_FAULT && driver.fault_latched);
    assert(port.sleeping && !driver.deadline_valid);
}

/* A latched reset with no controllable nSLEEP requires external intervention. */
static void test_reset_without_sleep(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.imode = DRV8874_IMODE_HIZ;
    cfg.port.capabilities &= (drv8874_capabilities_t)~DRV8874_CAP_SLEEP_CONTROL;
    cfg.port.set_sleep = NULL;
    cfg.initial_action = DRV8874_SAFE_BRAKE;
    cfg.fault_action = DRV8874_SAFE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 1000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_request_recovery(&driver, 2000U) == DRV8874_RESULT_UNSUPPORTED);
    assert(driver.fault_latched && port.sleep_calls == 0U);
}

/* Drive/brake complements pin duty and keeps logical duty in the snapshot. */
static void test_pwm_drive_brake(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_snapshot_t snap;
    cfg.control_mode = DRV8874_CONTROL_PWM;
    cfg.pwm_mode = DRV8874_PWM_DRIVE_BRAKE;
    cfg.port.capabilities |= DRV8874_CAP_PWM_IN2 | DRV8874_CAP_PWM_PAIR;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2500U) == DRV8874_RESULT_OK);
    assert(port.inputs[0].kind == DRV8874_INPUT_HIGH);
    assert(port.inputs[1].kind == DRV8874_INPUT_PWM && port.inputs[1].duty == 7500U);
    assert(drv8874_get_snapshot(&driver, &snap) == DRV8874_RESULT_OK);
    assert(snap.commanded_duty == 2500U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 2500U) ==
           DRV8874_RESULT_INVALID_STATE);
    assert(drv8874_brake(&driver) == DRV8874_RESULT_OK);
    assert(port.inputs[0].kind == DRV8874_INPUT_HIGH && port.inputs[1].kind == DRV8874_INPUT_HIGH);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 2500U) == DRV8874_RESULT_OK);
    assert(port.inputs[1].kind == DRV8874_INPUT_HIGH);
    assert(port.inputs[0].kind == DRV8874_INPUT_PWM && port.inputs[0].duty == 7500U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, DRV8874_DUTY_MAX) ==
           DRV8874_RESULT_OK);
    assert(port.inputs[0].duty == 0U);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_REVERSE, 0U) ==
           DRV8874_RESULT_INVALID_ARGUMENT);
    assert(drv8874_coast(&driver) == DRV8874_RESULT_OK);
    assert(port.inputs[0].kind == DRV8874_INPUT_LOW && port.inputs[1].kind == DRV8874_INPUT_LOW);
}

/* No drive/brake configuration is accepted without the explicit port capability. */
static void test_pwm_pair_capability(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_PWM;
    cfg.port.capabilities |= DRV8874_CAP_PWM_IN2;
    cfg.pwm_mode = DRV8874_PWM_DRIVE_BRAKE;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    cfg.pwm_mode = DRV8874_PWM_MODE_COUNT;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.control_mode = DRV8874_CONTROL_PH_EN;
    cfg.pwm_mode = DRV8874_PWM_DRIVE_BRAKE;
    cfg.port.capabilities |= DRV8874_CAP_PWM_PAIR;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_UNSUPPORTED);
    assert(port.input_calls == 0U && port.sleep_calls == 0U);
}

/* CBC full drive is unsupported even though the complemented pin would be low. */
static void test_pwm_brake_cbc(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    cfg.control_mode = DRV8874_CONTROL_PWM;
    cfg.pwm_mode = DRV8874_PWM_DRIVE_BRAKE;
    cfg.imode = DRV8874_IMODE_62K;
    cfg.port.capabilities |= DRV8874_CAP_PWM_IN2 | DRV8874_CAP_PWM_PAIR;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, DRV8874_DUTY_MAX) ==
           DRV8874_RESULT_UNSUPPORTED);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 9999U) == DRV8874_RESULT_OK);
    assert(port.inputs[1].duty == 1U);
}

/* A pre-write rejection keeps the previous command and does not fabricate a hardware fault. */
static void test_pwm_clean_rejection(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    init_clean(&driver, &port);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 3000U) == DRV8874_RESULT_OK);
    port.reject_inputs = true;
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 1U) ==
           DRV8874_RESULT_UNSUPPORTED);
    assert(driver.commanded_duty == 3000U && !driver.fault_latched);
    assert(port.inputs[0].duty == 3000U);
}

/* Test the actual adapter's pure compare conversion over every normalized duty. */
static void test_pwm_quantization(void)
{
    const uint32_t periods[] = {1U, 2U, 17U, 100U, 10000U, 65535U};
    uint32_t compare = 123U;
    for (size_t i = 0U; i < sizeof(periods) / sizeof(periods[0]); ++i) {
        for (uint32_t duty = 0U; duty <= DRV8874_DUTY_MAX; ++duty) {
            const uint32_t expected = periods[i] * duty / DRV8874_DUTY_MAX;
            const bool valid = duty == 0U || duty == DRV8874_DUTY_MAX ||
                               (expected != 0U && expected < periods[i]);
            compare = UINT32_MAX;
            assert(drv8874_stm32g0_pwm_compare(periods[i], (drv8874_duty_t)duty, &compare)
                   == valid);
            assert(compare == (valid ? expected : UINT32_MAX));
        }
    }
    assert(!drv8874_stm32g0_pwm_compare(0U, 1U, &compare));
    assert(!drv8874_stm32g0_pwm_compare(65536U, 1U, &compare));
    assert(!drv8874_stm32g0_pwm_compare(100U, 10001U, &compare));
    assert(!drv8874_stm32g0_pwm_compare(100U, 1U, NULL));
}

/* Use a nominal direct ADC chain with an explicit conservative linear ceiling. */
static drv8874_ipropi_calibration_t ipropi_cal(void)
{
    const drv8874_ipropi_calibration_t cal = {
        .adc_levels = 4096U,
        .resistor_mohm = 1000000U,
        .ratio_na_per_a = DRV8874_IPROPI_NOMINAL_NA_PER_A,
        .offset_uv = 0,
        .linear_limit_uv = 3000000U,
        .max_age_us = 100U
    };
    return cal;
}

/* Produce a settled sample in a qualifying conduction interval. */
static drv8874_ipropi_raw_t ipropi_raw(void)
{
    const drv8874_ipropi_raw_t raw = {
        .code = 2048U,
        .adc_ref_uv = 3300000U,
        .acquired_us = 1000U,
        .path = DRV8874_IPROPI_PATH_DRIVE,
        .settled = true,
        .clipped = false
    };
    return raw;
}

/* Verify units, rounding, gain and both signs of voltage offset. */
static void test_ipropi_calibration(void)
{
    drv8874_ipropi_calibration_t cal = ipropi_cal();
    const drv8874_ipropi_raw_t raw = ipropi_raw();
    drv8874_ipropi_sample_t sample = {0};

    assert(drv8874_ipropi_convert(&cal, &raw, 1010U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.voltage_uv == 1650000U && sample.current_ma == 3667U);
    assert(sample.acquired_us == 1000U && sample.age_us == 10U);
    assert(sample.path == DRV8874_IPROPI_PATH_DRIVE && !sample.below_offset);
    cal.offset_uv = 150000;
    assert(drv8874_ipropi_convert(&cal, &raw, 1010U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.current_ma == 3333U);
    cal.ratio_na_per_a = 500000U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1010U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.current_ma == 3000U);
    cal.offset_uv = -100000;
    assert(drv8874_ipropi_convert(&cal, &raw, 1010U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.current_ma == 3500U);
    cal.offset_uv = 1700000;
    assert(drv8874_ipropi_convert(&cal, &raw, 1010U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.current_ma == 0U && sample.below_offset);
}

/* Check modular time boundaries and reject future or over-age acquisitions. */
static void test_ipropi_age(void)
{
    const drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_raw_t raw = ipropi_raw();
    drv8874_ipropi_sample_t sample = {0};

    raw.acquired_us = UINT32_MAX - 49U;
    assert(drv8874_ipropi_convert(&cal, &raw, 50U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.age_us == 100U);
    sample.current_ma = 123U;
    assert(drv8874_ipropi_convert(&cal, &raw, 51U, &sample) == DRV8874_IPROPI_STALE);
    assert(sample.current_ma == 123U);
    raw.acquired_us = 200U;
    assert(drv8874_ipropi_convert(&cal, &raw, 199U, &sample) == DRV8874_IPROPI_STALE);
    assert(sample.current_ma == 123U);
}

/* Reject missing path, unsettled sample, clamp threshold and clipped ADC. */
static void test_ipropi_quality(void)
{
    drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_raw_t raw = ipropi_raw();
    drv8874_ipropi_sample_t sample = {.current_ma = 987U};

    raw.path = DRV8874_IPROPI_PATH_INVALID;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_PATH);
    raw.path = DRV8874_IPROPI_PATH_BRAKE;
    raw.settled = false;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_PATH);
    raw.settled = true;
    raw.clipped = true;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_SATURATED);
    raw.clipped = false;
    cal.linear_limit_uv = 1650000U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_SATURATED);
    cal.linear_limit_uv = 6000000U;
    raw.code = 4095U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_SATURATED);
    assert(sample.current_ma == 987U);
    raw.code = 0U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_OK);
    assert(sample.current_ma == 0U && !sample.below_offset);
}

/* Exercise bad calibration, invalid code/reference, and result overflow. */
static void test_ipropi_range(void)
{
    drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_raw_t raw = ipropi_raw();
    drv8874_ipropi_sample_t sample = {.current_ma = 77U};

    assert(drv8874_ipropi_convert(NULL, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_ARGUMENT);
    cal.adc_levels = 4095U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_ARGUMENT);
    cal = ipropi_cal();
    cal.ratio_na_per_a = 0U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_ARGUMENT);
    cal = ipropi_cal();
    raw.code = 4096U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_ARGUMENT);
    raw = ipropi_raw();
    raw.adc_ref_uv = 0U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_INVALID_ARGUMENT);
    raw = ipropi_raw();
    cal.resistor_mohm = 1U;
    cal.ratio_na_per_a = 1U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_RANGE);
    assert(sample.current_ma == 77U);
}

/* Sweep a full 12-bit code space against an independent rational reference.
 * At nominal gain, two-stage voltage/current rounding differs by at most 1 mA. */
static void test_ipropi_sweep(void)
{
    drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_raw_t raw = ipropi_raw();
    drv8874_ipropi_sample_t sample = {0};
    uint32_t previous = 0U;
    cal.linear_limit_uv = 3300000U;

    for (uint32_t code = 0U; code < 4095U; ++code) {
        raw.code = code;
        const uint64_t denominator = UINT64_C(4096) * 450U;
        const uint32_t expected = (uint32_t)(((uint64_t)code * 3300000U +
            denominator / 2U) / denominator);
        assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_OK);
        assert(sample.current_ma >= previous);
        assert(sample.current_ma <= expected + 1U && expected <= sample.current_ma + 1U);
        previous = sample.current_ma;
    }
    raw.code = 4095U;
    assert(drv8874_ipropi_convert(&cal, &raw, 1000U, &sample) == DRV8874_IPROPI_SATURATED);
}

/* Check capability binding and provider errors without altering output commands. */
static void test_ipropi_provider(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    const drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_sample_t sample = {.current_ma = 55U};
    cfg.port.capabilities |= DRV8874_CAP_IPROPI_RAW;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_INVALID_ARGUMENT);
    cfg.port.read_ipropi_raw = fake_raw;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_read_ipropi(&driver, &cal, 1000U, &sample) == DRV8874_RESULT_SAMPLE_INVALID);
    assert(port.raw_reads == 0U);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2500U) == DRV8874_RESULT_OK);
    port.raw = ipropi_raw();
    port.raw.acquired_us = 2010U;
    const unsigned calls = port.input_calls;
    port.raw_result = DRV8874_PORT_NO_SAMPLE;
    assert(drv8874_read_ipropi(&driver, &cal, 2020U, &sample) == DRV8874_RESULT_SAMPLE_INVALID);
    port.raw_result = DRV8874_PORT_ERROR;
    assert(drv8874_read_ipropi(&driver, &cal, 2020U, &sample) == DRV8874_RESULT_IO_ERROR);
    assert(sample.current_ma == 55U);
    port.raw_result = DRV8874_PORT_OK;
    assert(drv8874_read_ipropi(&driver, &cal, 2020U, &sample) == DRV8874_RESULT_OK);
    assert(sample.current_ma == 3667U && port.input_calls == calls);
}

/* State and actual reported conduction path must be compatible. */
static void test_ipropi_path_gate(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = ph_en_config(&port);
    const drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_sample_t sample = {0};
    cfg.port.capabilities |= DRV8874_CAP_IPROPI_RAW;
    cfg.port.read_ipropi_raw = fake_raw;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    port.raw = ipropi_raw();
    port.raw.acquired_us = 2000U;
    assert(drv8874_read_ipropi(&driver, &cal, 2010U, &sample) == DRV8874_RESULT_SAMPLE_INVALID);
    port.raw.path = DRV8874_IPROPI_PATH_BRAKE;
    assert(drv8874_read_ipropi(&driver, &cal, 2010U, &sample) == DRV8874_RESULT_OK);
    port.raw.path = DRV8874_IPROPI_PATH_INDEPENDENT_SUM;
    assert(drv8874_read_ipropi(&driver, &cal, 2010U, &sample) == DRV8874_RESULT_SAMPLE_INVALID);
    port.fault_active = true;
    assert(drv8874_poll_fault(&driver, 2020U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_read_ipropi(&driver, &cal, 2020U, &sample) == DRV8874_RESULT_FAULT_ACTIVE);
}

/* Nominal board envelope for preflight tests. */
static drv8874_board_t board_fixture(void)
{
    const drv8874_board_t board = {
        .pmode = DRV8874_PMODE_LOW,
        .imode = DRV8874_IMODE_GND,
        .current_topology = DRV8874_CURRENT_REGULATE,
        .vm_min_mv = 4500U,
        .vm_max_mv = 37000U,
        .pwm_hz = {20000U, 0U},
        .peak_output_ma = 4000U,
        .vref_min_uv = 900000U,
        .vref_max_uv = 900000U,
        .resistor_min_mohm = 1000000U,
        .resistor_max_mohm = 1000000U,
        .mirror_peak_ua = 1800U
    };
    return board;
}

/* Verify nominal trip and resistor tolerance calculations. */
static void test_board_nominal(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = ph_en_config(&port);
    drv8874_board_t board = board_fixture();
    drv8874_board_info_t info = {0};
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_OK);
    assert(info.regulation_requested && info.trip_low_ma == 2000U && info.trip_high_ma == 2000U);
    board.resistor_min_mohm = 900000U;
    board.resistor_max_mohm = 1100000U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_OK);
    assert(info.trip_low_ma == 1818U && info.trip_high_ma == 2223U);
    assert(port.input_calls == 0U && port.sleep_calls == 0U);
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_OK);
}

/* Invalid digital declarations must not touch the hardware. */
static void test_board_digital(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = ph_en_config(&port);
    drv8874_board_t board = board_fixture();
    board.pmode = DRV8874_PMODE_HIGH;
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.imode = DRV8874_IMODE_62K;
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.pwm_hz[0] = 100001U;
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.vm_max_mv = 37001U;
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.pwm_hz[1] = 20000U;
    assert(drv8874_init_checked(&driver, &cfg, &board) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(port.input_calls == 0U && port.sleep_calls == 0U);
}

/* Strict headroom and grounded topology checks. */
static void test_board_analog(void)
{
    fake_port_t port = {0};
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_board_t board = board_fixture();
    drv8874_board_info_t info = {.trip_high_ma = 99U};
    board.current_topology = DRV8874_CURRENT_SENSE_ONLY;
    board.vref_min_uv = 2000000U;
    board.vref_max_uv = 2000000U;
    board.sense_margin_uv = 200000U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
    assert(info.trip_high_ma == 99U);
    board.sense_margin_uv = 199999U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_OK);
    assert(!info.regulation_requested && info.trip_high_ma == 0U);
    board.current_topology = DRV8874_CURRENT_GROUNDED;
    board.resistor_min_mohm = 0U;
    board.resistor_max_mohm = 0U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_OK);
    cfg.port.capabilities |= DRV8874_CAP_IPROPI_RAW;
    cfg.port.read_ipropi_raw = fake_raw;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
}

/* Independent mode cannot request integrated current regulation. */
static void test_board_independent(void)
{
    fake_port_t port = {0};
    drv8874_config_t cfg = ph_en_config(&port);
    drv8874_board_t board = board_fixture();
    drv8874_board_info_t info = {0};
    cfg.control_mode = DRV8874_CONTROL_INDEPENDENT;
    board.pmode = DRV8874_PMODE_HIZ;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_UNSUPPORTED);
}

/* Reject out-of-envelope current and reference values. */
static void test_board_limits(void)
{
    fake_port_t port = {0};
    const drv8874_config_t cfg = ph_en_config(&port);
    drv8874_board_t board = board_fixture();
    drv8874_board_info_t info = {0};
    board.peak_output_ma = 1999U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.vref_max_uv = 3600001U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.mirror_peak_ua = 3001U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
    board = board_fixture();
    board.mirror_peak_ua = 899U;
    assert(drv8874_validate_board(&cfg, &board, &info) == DRV8874_RESULT_INVALID_ARGUMENT);
}

/* Guarded startup cannot accept wake before the initial explicit ACK. */
static void test_guarded_startup_ack(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(port.inhibited && port.sleeping && driver.fault_latched);
    assert(!driver.fault_active && driver.diagnostics.fault_assertion_count == 0U);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(!driver.deadline_valid && driver.runtime_state == DRV8874_STATE_SLEEPING);
    wake_ready(&driver);
    assert(!port.inhibited && !driver.fault_latched);
}

/* Failed initial inhibit leaves the instance unpublished and requests safe outputs. */
static void test_guarded_startup_error(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    port.fail_inhibit = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_IO_ERROR);
    assert(driver.signature == 0U && port.sleeping);
    assert(drv8874_wake(&driver, 0U) == DRV8874_RESULT_NOT_INITIALIZED);
}

/* A mailbox and a subsequent live sample describe one guarded ACK epoch. */
static void test_guarded_fault_epoch(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = guarded_config(&port);
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    fake_capture_edge(&port);
    port.fault_active = true;
    assert(drv8874_service(&driver, 3000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(drv8874_poll_fault(&driver, 3001U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.diagnostics.fault_assertion_count == 1U);
    assert(driver.diagnostics.last_fault_time_us == 3000U);
    port.fault_active = false;
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    fake_capture_edge(&port);
    assert(drv8874_service(&driver, 4000U) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(driver.diagnostics.fault_assertion_count == 2U);
}

/* Never publish a current record if guard evidence is pending or arrives during acquisition read. */
static void test_ipropi_guard_race(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    drv8874_config_t cfg = guarded_config(&port);
    const drv8874_ipropi_calibration_t cal = ipropi_cal();
    drv8874_ipropi_sample_t sample = {.current_ma = 77U};
    cfg.port.capabilities |= DRV8874_CAP_IPROPI_RAW;
    cfg.port.read_ipropi_raw = fake_raw;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    wake_ready(&driver);
    assert(drv8874_drive(&driver, DRV8874_DIRECTION_FORWARD, 2500U) == DRV8874_RESULT_OK);
    port.raw = ipropi_raw();
    port.raw.acquired_us = 2000U;
    port.edge_on_raw = true;
    assert(drv8874_read_ipropi(&driver, &cal, 2010U, &sample) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(sample.current_ma == 77U && driver.fault_latched && port.sleeping);
    assert(port.raw_reads == 1U);
    assert(drv8874_sleep(&driver) == DRV8874_RESULT_OK);
    assert(drv8874_clear_fault_latch(&driver) == DRV8874_RESULT_OK);
    fake_capture_edge(&port);
    assert(drv8874_read_ipropi(&driver, &cal, 2020U, &sample) == DRV8874_RESULT_FAULT_ACTIVE);
    assert(port.raw_reads == 1U && sample.current_ma == 77U);
}

/* Failed safe initialization is diagnosable without publishing an instance. */
static void test_init_uncertainty(void)
{
    fake_port_t port = {0};
    drv8874_t driver = DRV8874_INSTANCE_INITIALIZER;
    const drv8874_config_t cfg = ph_en_config(&port);
    drv8874_diagnostics_t diag;
    port.fail_sleep = true;
    port.fail_inputs = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_IO_ERROR);
    assert(driver.signature == 0U);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.init_output_uncertain);
    port.fail_sleep = false;
    port.fail_inputs = false;
    port.fail_fault_read = true;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_IO_ERROR);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(diag.init_output_uncertain);
    port.fail_fault_read = false;
    assert(drv8874_init(&driver, &cfg) == DRV8874_RESULT_OK);
    assert(drv8874_get_diagnostics(&driver, &diag) == DRV8874_RESULT_OK);
    assert(!diag.init_output_uncertain);
}

typedef void (*test_fn_t)(void);
typedef struct {
    const char *name;
    test_fn_t run;
} test_entry_t;

static const test_entry_t tests[] = {
    {"init_guards", test_init_guards},
    {"bad_configs", test_bad_configs},
    {"init_port_failures", test_init_port_failures},
    {"wake_drive_stop", test_wake_drive_stop},
    {"command_port_errors", test_command_port_errors},
    {"fault_manual_recovery", test_fault_and_manual_recovery},
    {"recovery_reassert", test_recovery_fault_reasserted},
    {"recovery_io", test_recovery_io_failures},
    {"fault_while_sleeping", test_fault_while_sleeping},
    {"wake_wraparound", test_wake_wraparound},
    {"pwm_mode", test_pwm_mode},
    {"independent_mode", test_independent_mode},
    {"current_events", test_current_and_events},
    {"init_active_fault", test_init_active_fault},
    {"wake_sleep_error", test_wake_sleep_callback_error},
    {"fault_action_io", test_fault_action_callback_error},
    {"recovery_safe_io", test_recovery_safe_inputs_error},
    {"current_null_getters", test_current_unsupported_and_null_getters},
    {"independent_invalid", test_independent_argument_and_port_errors},
    {"zero_deadline", test_zero_deadline},
    {"unsampled_fault", test_unsampled_short_fault},
    {"config_modes", test_more_invalid_config_modes},
    {"config_matrix", test_config_validation_matrix},
    {"instance_guards", test_instance_guard_matrix},
    {"recovery_active_denied", test_recovery_rejects_active_fault},
    {"sleep_no_capability", test_sleep_without_capability},
    {"wake_delayed_anchor", test_wake_delayed_anchor},
    {"wake_fault_sample", test_wake_fault_sample},
    {"wake_fault_read_error", test_wake_fault_read_error},
    {"clear_latch_fresh_sample", test_clear_latch_fresh_sample},
    {"guarded_short_pulse", test_guarded_short_pulse},
    {"guarded_command_race", test_guarded_command_race},
    {"guarded_rearm_race", test_guarded_rearm_race},
    {"guarded_inhibit_failure", test_guarded_inhibit_failure},
    {"guarded_mailbox_error", test_guarded_mailbox_error},
    {"guard_config", test_guard_config},
    {"imode_matrix", test_imode_matrix},
    {"imode_invalid", test_imode_invalid},
    {"imode_independent", test_imode_independent},
    {"cbc_conservative_fault", test_cbc_conservative_fault},
    {"latched_reset", test_latched_reset},
    {"latched_reset_persistent", test_latched_reset_persistent},
    {"reset_without_sleep", test_reset_without_sleep},
    {"pwm_drive_brake", test_pwm_drive_brake},
    {"pwm_pair_capability", test_pwm_pair_capability},
    {"pwm_brake_cbc", test_pwm_brake_cbc},
    {"pwm_clean_rejection", test_pwm_clean_rejection},
    {"pwm_quantization", test_pwm_quantization},
    {"ipropi_calibration", test_ipropi_calibration},
    {"ipropi_age", test_ipropi_age},
    {"ipropi_quality", test_ipropi_quality},
    {"ipropi_range", test_ipropi_range},
    {"ipropi_sweep", test_ipropi_sweep},
    {"ipropi_provider", test_ipropi_provider},
    {"ipropi_path_gate", test_ipropi_path_gate},
    {"board_nominal", test_board_nominal},
    {"board_digital", test_board_digital},
    {"board_analog", test_board_analog},
    {"board_independent", test_board_independent},
    {"board_limits", test_board_limits},
    {"guarded_startup_ack", test_guarded_startup_ack},
    {"guarded_startup_error", test_guarded_startup_error},
    {"guarded_fault_epoch", test_guarded_fault_epoch},
    {"ipropi_guard_race", test_ipropi_guard_race},
    {"init_uncertainty", test_init_uncertainty}
};

int main(int argc, char **argv)
{
    size_t i;
    if (argc != 2) {
        return 2;
    }
    for (i = 0U; i < sizeof(tests) / sizeof(tests[0]); ++i) {
        if (strcmp(argv[1], "--list") == 0) {
            puts(tests[i].name);
        } else if (strcmp(argv[1], tests[i].name) == 0) {
            tests[i].run();
            printf("PASS %s\n", tests[i].name);
            return 0;
        }
    }
    return strcmp(argv[1], "--list") == 0 ? 0 : 2;
}
