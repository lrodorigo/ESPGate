import gzip

import esphome.codegen as cg
from esphome.components import web_server_base
from esphome.components.web_server_base import CONF_WEB_SERVER_BASE_ID
import esphome.config_validation as cv
from esphome.components import wifi
from esphome.const import CONF_ID
from esphome.core import CORE

CODEOWNERS = ["@lrodorigo"]
DEPENDENCIES = ["wifi"]
AUTO_LOAD = ["web_server_base", "json"]

gate_telegram_ns = cg.esphome_ns.namespace("gate_telegram")
GateTelegram = gate_telegram_ns.class_("GateTelegram", cg.Component)
gate_ui_ns = cg.esphome_ns.namespace("gate_ui")
GateUI = gate_ui_ns.class_("GateUI", cg.Component)
GateController = cg.esphome_ns.namespace("gate_controller").class_("GateController", cg.Component)

CONF_HTML = "html"
CONF_TELEGRAM_ID = "telegram_id"
CONF_CONTROLLER_ID = "controller_id"
CONF_RAW_DATA_ID = "raw_data_id"
CONF_PASSWORD = "password"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(GateUI),
        cv.GenerateID(CONF_WEB_SERVER_BASE_ID): cv.use_id(web_server_base.WebServerBase),
        cv.GenerateID(CONF_RAW_DATA_ID): cv.declare_id(cg.uint8),
        cv.Optional(CONF_HTML, default="ui/config.html"): cv.string,
        cv.Optional(CONF_TELEGRAM_ID): cv.use_id(GateTelegram),
        # Without it the API is mocked (bench preview on a bare board).
        cv.Optional(CONF_CONTROLLER_ID): cv.use_id(GateController),
        # Asked by the browser (user "admin") for every page and API call. Empty: no password.
        cv.Optional(CONF_PASSWORD, default=""): cv.string,
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    base = await cg.get_variable(config[CONF_WEB_SERVER_BASE_ID])
    var = cg.new_Pvariable(config[CONF_ID], base)
    await cg.register_component(var, config)
    if config[CONF_PASSWORD]:
        cg.add_define("USE_WEBSERVER_AUTH")  # enables authenticate() in the web server
        cg.add(var.set_password(config[CONF_PASSWORD]))
    if CONF_TELEGRAM_ID in config:
        cg.add(var.set_telegram(await cg.get_variable(config[CONF_TELEGRAM_ID])))
    if CONF_CONTROLLER_ID in config:
        cg.add_define("USE_GATE_CONTROLLER")
        cg.add(var.set_controller(await cg.get_variable(config[CONF_CONTROLLER_ID])))

    with open(CORE.relative_config_path(config[CONF_HTML]), "rb") as f:
        data = gzip.compress(f.read(), 9, mtime=0)
    arr = cg.progmem_array(config[CONF_RAW_DATA_ID], list(data))
    cg.add(var.set_html(arr, len(data)))
