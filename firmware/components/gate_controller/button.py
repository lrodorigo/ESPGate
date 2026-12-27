import esphome.codegen as cg
from esphome.components import button
import esphome.config_validation as cv

from . import gate_ns
from .cover import GateController

CONF_GATE_ID = "gate_id"
CONF_ACTION = "action"

GateCommandButton = gate_ns.class_("GateCommandButton", button.Button, cg.Component)
GateCmd = cg.global_ns.namespace("gate_fsm").enum("Cmd", is_class=True)

ACTIONS = {
    "pedestrian": GateCmd.PEDESTRIAN,
    "toggle_reverse": GateCmd.TOGGLE_REVERSE,
    "toggle": GateCmd.TOGGLE,
    "open": GateCmd.OPEN,
    "close": GateCmd.CLOSE,
    "stop": GateCmd.STOP,
}

CONFIG_SCHEMA = (
    button.button_schema(GateCommandButton)
    .extend(
        {
            cv.Required(CONF_GATE_ID): cv.use_id(GateController),
            cv.Optional(CONF_ACTION, default="pedestrian"): cv.enum(ACTIONS, lower=True),
        }
    )
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    var = await button.new_button(config)
    await cg.register_component(var, config)
    cg.add(var.set_parent(await cg.get_variable(config[CONF_GATE_ID])))
    cg.add(var.set_command(config[CONF_ACTION]))
