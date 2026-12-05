import esphome.codegen as cg
from esphome.components import binary_sensor, cover, output
import esphome.config_validation as cv
from esphome.const import CONF_CLOSE_DURATION, CONF_OPEN_DURATION

from . import gate_ns

AUTO_LOAD = ["binary_sensor", "output"]

GateController = gate_ns.class_("GateController", cover.Cover, cg.Component)

CONF_PWR_OUTPUT = "pwr_output"
CONF_DIR_OUTPUT = "dir_output"
CONF_NEUTRAL_OUTPUT = "neutral_output"
CONF_LAMP_OUTPUT = "lamp_output"
CONF_AUX_OUTPUT = "aux_output"
CONF_BUTTON2 = "button2"
CONF_RF = [f"rf{n}" for n in (1, 2, 3, 4)]
CONF_PHOTO1 = "photo1"
CONF_PHOTO2 = "photo2"
CONF_LIMIT_OPEN = "limit_open"
CONF_LIMIT_CLOSE = "limit_close"
CONF_BUTTON = "button"
CONF_TRAVEL_MARGIN = "travel_margin"
CONF_PREFLASH = "preflash"
CONF_AUTO_CLOSE = "auto_close"
CONF_LAMP_BLINK = "lamp_blink"
CONF_OFF_BEFORE_DIR = "off_before_dir"
CONF_DIR_TO_L_DELAY = "dir_to_l_delay"
CONF_L_TO_N_DELAY = "l_to_n_delay"

# Must match gate::PhotoMode in gate_logic.h
PHOTO_MODES = {"ignore": 0, "block": 1, "reverse": 2, "wait": 3}

ms = cv.positive_time_period_milliseconds

CONFIG_SCHEMA = (
    cover.cover_schema(GateController)
    .extend(
        {
            cv.Required(CONF_PWR_OUTPUT): cv.use_id(output.BinaryOutput),
            cv.Required(CONF_DIR_OUTPUT): cv.use_id(output.BinaryOutput),
            cv.Required(CONF_NEUTRAL_OUTPUT): cv.use_id(output.BinaryOutput),
            cv.Optional(CONF_LAMP_OUTPUT): cv.use_id(output.BinaryOutput),
            cv.Optional(CONF_AUX_OUTPUT): cv.use_id(output.BinaryOutput),
            cv.Required(CONF_LIMIT_OPEN): cv.use_id(binary_sensor.BinarySensor),
            cv.Required(CONF_LIMIT_CLOSE): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_PHOTO1): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_PHOTO2): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_BUTTON): cv.use_id(binary_sensor.BinarySensor),
            cv.Optional(CONF_BUTTON2): cv.use_id(binary_sensor.BinarySensor),
            **{cv.Optional(k): cv.use_id(binary_sensor.BinarySensor) for k in CONF_RF},
            cv.Required(CONF_OPEN_DURATION): ms,
            cv.Required(CONF_CLOSE_DURATION): ms,
            cv.Optional(CONF_TRAVEL_MARGIN, default="3s"): ms,
            cv.Optional(CONF_PREFLASH, default="3s"): ms,
            cv.Optional(CONF_AUTO_CLOSE, default="0s"): ms,
            cv.Optional(CONF_LAMP_BLINK, default="0s"): ms,  # 0 = steady
            cv.Optional(CONF_OFF_BEFORE_DIR, default="2s"): cv.All(
                ms, cv.Range(min=cv.TimePeriod(milliseconds=2000))
            ),
            cv.Optional(CONF_DIR_TO_L_DELAY, default="50ms"): ms,
            cv.Optional(CONF_L_TO_N_DELAY, default="50ms"): ms,
            # photoN_closing / photoN_opening: ignore | block | reverse | wait (stop, open when the beam is clear)
            **{
                cv.Optional(f"photo{n}_{d}", default=default): cv.one_of(
                    *PHOTO_MODES, lower=True
                )
                for n in (1, 2)
                for d, default in (("closing", "reverse"), ("opening", "block"))
            },
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    var = await cover.new_cover(config)
    await cg.register_component(var, config)

    for key, setter in (
        (CONF_PWR_OUTPUT, var.set_pwr_output),
        (CONF_DIR_OUTPUT, var.set_dir_output),
        (CONF_NEUTRAL_OUTPUT, var.set_neutral_output),
        (CONF_LAMP_OUTPUT, var.set_lamp_output),
        (CONF_PHOTO1, var.set_photo1),
        (CONF_PHOTO2, var.set_photo2),
        (CONF_LIMIT_OPEN, var.set_limit_open),
        (CONF_LIMIT_CLOSE, var.set_limit_close),
        (CONF_BUTTON, var.set_button),
        (CONF_BUTTON2, var.set_button2),
        (CONF_AUX_OUTPUT, var.set_aux_output),
    ):
        if key in config:
            cg.add(setter(await cg.get_variable(config[key])))
    for i, key in enumerate(CONF_RF):
        if key in config:
            cg.add(var.set_input(i + 2, await cg.get_variable(config[key])))

    cg.add(var.set_open_duration(config[CONF_OPEN_DURATION]))
    cg.add(var.set_close_duration(config[CONF_CLOSE_DURATION]))
    cg.add(var.set_travel_margin(config[CONF_TRAVEL_MARGIN]))
    cg.add(var.set_preflash(config[CONF_PREFLASH]))
    cg.add(var.set_auto_close(config[CONF_AUTO_CLOSE]))
    cg.add(var.set_lamp_blink(config[CONF_LAMP_BLINK]))
    cg.add(var.set_off_before_dir(config[CONF_OFF_BEFORE_DIR]))
    cg.add(var.set_dir_to_l(config[CONF_DIR_TO_L_DELAY]))
    cg.add(var.set_l_to_n_delay(config[CONF_L_TO_N_DELAY]))
    for n in (1, 2):
        for d in ("closing", "opening"):
            mode = PHOTO_MODES[config[f"photo{n}_{d}"]]
            cg.add(var.set_photo_mode(n - 1, d == "closing", mode))
