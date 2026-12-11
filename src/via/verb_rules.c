/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 *
 * THIS IS GENERATED CODE AND DO NOT EDIT
 */
#include "vii/meta.h"

const struct vii_verb_rule vii_verb_rules[V_VERB_COUNT] = {
    [V_VERB_CREATE] = {.collapse = 0, .checks_list = 1, .writes_values = 1},
    [V_VERB_GET] = {.collapse = 1, .checks_list = 1, .writes_values = 0},
    [V_VERB_SET] = {.collapse = 1, .checks_list = 1, .writes_values = 1},
    [V_VERB_DELETE] = {.collapse = 0, .checks_list = 0, .writes_values = 0},
    [V_VERB_SUBSCRIBE] = {.collapse = 1, .checks_list = 1, .writes_values = 0},
    [V_VERB_UNSUBSCRIBE] = {.collapse = 1, .checks_list = 1, .writes_values = 0},
    [V_VERB_NOTIFY] = {.collapse = 0, .checks_list = 1, .writes_values = 1},
};
