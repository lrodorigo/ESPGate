import esphome.codegen as cg
from esphome.components import sensor
import esphome.config_validation as cv
from esphome.const import (
    DEVICE_CLASS_DURATION,
    ENTITY_CATEGORY_DIAGNOSTIC,
    STATE_CLASS_TOTAL_INCREASING,
    UNIT_SECOND,
)

from .cover import GateController

CONF_GATE_ID = "gate_id"
CONF_UPTIME_TOTAL = "uptime_total"
CONF_UPTIME_BOOT = "uptime_boot"
CONF_RELAY_PWR_CYCLES = "relay_pwr_cycles"
CONF_RELAY_DIR_CYCLES = "relay_dir_cycles"
CONF_RELAY_N1_CYCLES = "relay_n1_cycles"
CONF_RELAY_AUX_CYCLES = "relay_aux_cycles"

_UPTIME_SCHEMA = sensor.sensor_schema(
    unit_of_measurement=UNIT_SECOND,
    icon="mdi:timer-outline",
    accuracy_decimals=0,
    device_class=DEVICE_CLASS_DURATION,
    state_class=STATE_CLASS_TOTAL_INCREASING,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)

_CYCLE_SCHEMA = sensor.sensor_schema(
    icon="mdi:counter",
    accuracy_decimals=0,
    state_class=STATE_CLASS_TOTAL_INCREASING,
    entity_category=ENTITY_CATEGORY_DIAGNOSTIC,
)

CONFIG_SCHEMA = cv.Schema(
    {
        cv.Required(CONF_GATE_ID): cv.use_id(GateController),
        cv.Optional(CONF_UPTIME_TOTAL): _UPTIME_SCHEMA,
        cv.Optional(CONF_UPTIME_BOOT): _UPTIME_SCHEMA,
        cv.Optional(CONF_RELAY_PWR_CYCLES): _CYCLE_SCHEMA,
        cv.Optional(CONF_RELAY_DIR_CYCLES): _CYCLE_SCHEMA,
        cv.Optional(CONF_RELAY_N1_CYCLES): _CYCLE_SCHEMA,
        cv.Optional(CONF_RELAY_AUX_CYCLES): _CYCLE_SCHEMA,
    }
)


async def to_code(config):
    parent = await cg.get_variable(config[CONF_GATE_ID])
    for key, setter in (
        (CONF_UPTIME_TOTAL, parent.set_uptime_sensor),
        (CONF_UPTIME_BOOT, parent.set_boot_uptime_sensor),
        (CONF_RELAY_PWR_CYCLES, parent.set_pwr_cycles_sensor),
        (CONF_RELAY_DIR_CYCLES, parent.set_dir_cycles_sensor),
        (CONF_RELAY_N1_CYCLES, parent.set_n1_cycles_sensor),
        (CONF_RELAY_AUX_CYCLES, parent.set_aux_cycles_sensor),
    ):
        if key in config:
            sens = await sensor.new_sensor(config[key])
            cg.add(setter(sens))
