import esphome.codegen as cg
from esphome.components import switch
import esphome.config_validation as cv

from . import gate_ns
from .cover import GateController

CONF_GATE_ID = "gate_id"

GateAuxSwitch = gate_ns.class_("GateAuxSwitch", switch.Switch, cg.Component)

CONFIG_SCHEMA = (
    switch.switch_schema(GateAuxSwitch)
    .extend({cv.Required(CONF_GATE_ID): cv.use_id(GateController)})
    .extend(cv.COMPONENT_SCHEMA)
)


async def to_code(config):
    var = await switch.new_switch(config)
    await cg.register_component(var, config)
    cg.add(var.set_parent(await cg.get_variable(config[CONF_GATE_ID])))
