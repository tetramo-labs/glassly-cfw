#include "cfw.h"

static int hint_key_is(const char *key, const char *want) {
    while (*want) { if (*key != *want) return 0; key++; want++; }
    return *key == 0;
}

const char *cfw_disconnect_hint(void *i18n, const char *key) {
    static const char hint[]  = "Glassly CFW v" REV_TEXT "\nOpen the Glassly App to connect";
    static const char hint1[] = "Glassly CFW v" REV_TEXT "\nInstall the Glassly App";
    static const char hint2[] = "Follow the app's guide to pair";
    static const char hint3[] = "Hold the Crown for 5 seconds to exit pairing";
    static const char setup[] = "Connect to the Glassly App to finish setup";
    if (!key) return "";
    if (hint_key_is(key, "launcher.disonnect_hint")) return hint;
    if (hint_key_is(key, "launcher.setupview_hint1")) return hint1;
    if (hint_key_is(key, "launcher.setupview_hint2")) return hint2;
    if (hint_key_is(key, "launcher.setupview_hint3")) return hint3;
    if (hint_key_is(key, "launcher.setupview_disconnect")) return setup;
    return fw_i18n_get_text(i18n, key);
}

const char *cfw_bond_language(void *self) {
    (void)self;
    return 0;
}

const char *cfw_bond_text(void *i18n, const char *key) {
    static const char step1[] = "Pair with the Glassly App";
    static const char hint1[] = "Install the Glassly App";
    static const char hint2[] = "Follow the app's guide to pair";
    static const char leave[] = "Hold the Crown for 5 seconds to exit pairing";
    if (!key) return "";
    if (hint_key_is(key, "launcher.bondview_step1")) return step1;
    if (hint_key_is(key, "launcher.bondview_step1_hint1")) return hint1;
    if (hint_key_is(key, "launcher.bondview_step1_hint2")) return hint2;
    if (hint_key_is(key, "launcher.bondview_rebond_exit_hint")) return leave;
    const char *t = fw_i18n_text_for_language(i18n, "en-US", key);
    return t && *t ? t : fw_i18n_get_text(i18n, key);
}

void cfw_bond_name_label(void *label, const char *name) {
    (void)name;
    fw_label_set_text(label, "RayNeo iO Glassly CFW v" REV_TEXT);
}

void cfw_hint_unregistered(void *i18n, void *label, const char *key) {
    (void)i18n; (void)label; (void)key;
}
