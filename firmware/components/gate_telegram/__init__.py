import esphome.codegen as cg
from esphome import automation
from esphome.components import esp32
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_TRIGGER_ID

CODEOWNERS = ["@lrodorigo"]
DEPENDENCIES = ["wifi", "esp32"]
AUTO_LOAD = ["json"]

gate_telegram_ns = cg.esphome_ns.namespace("gate_telegram")
GateTelegram = gate_telegram_ns.class_("GateTelegram", cg.Component)
CommandTrigger = gate_telegram_ns.class_("CommandTrigger", automation.Trigger.template(cg.std_string))

CONF_TOKEN = "token"
CONF_CHAT_ID = "chat_id"
CONF_VERIFY_SSL = "verify_ssl"
CONF_ON_COMMAND = "on_command"

CONFIG_SCHEMA = cv.Schema(
    {
        cv.GenerateID(): cv.declare_id(GateTelegram),
        cv.Optional(CONF_TOKEN, default=""): cv.string,
        # Defaults only: the UI saves token and chat in NVS. Only messages from the chat are obeyed.
        cv.Optional(CONF_CHAT_ID, default=""): cv.string,
        cv.Optional(CONF_VERIFY_SSL, default=True): cv.boolean,
        cv.Optional(CONF_ON_COMMAND): automation.validate_automation(
            {cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(CommandTrigger)}
        ),
    }
).extend(cv.COMPONENT_SCHEMA)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_token(config[CONF_TOKEN]))
    cg.add(var.set_chat_id(config[CONF_CHAT_ID]))
    cg.add(var.set_verify_ssl(config[CONF_VERIFY_SSL]))

    esp32.include_builtin_idf_component("esp_http_client")
    verify = config[CONF_VERIFY_SSL]
    if verify:
        esp32.add_idf_sdkconfig_option("CONFIG_MBEDTLS_CERTIFICATE_BUNDLE", True)
    esp32.add_idf_sdkconfig_option("CONFIG_MBEDTLS_DYNAMIC_BUFFER", True)
    esp32.add_idf_sdkconfig_option("CONFIG_ESP_TLS_INSECURE", not verify)
    esp32.add_idf_sdkconfig_option("CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY", not verify)

    for conf in config.get(CONF_ON_COMMAND, []):
        trig = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trig, [(cg.std_string, "cmd")], conf)
