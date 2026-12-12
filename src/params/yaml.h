/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#ifndef PARAMS_YAML_H
#define PARAMS_YAML_H

#include "params/desc.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    VPARAM_YAML_EV_STREAM_START = 1,
    VPARAM_YAML_EV_STREAM_END,
    VPARAM_YAML_EV_DOC_START,
    VPARAM_YAML_EV_DOC_END,
    VPARAM_YAML_EV_MAP_START,
    VPARAM_YAML_EV_MAP_END,
    VPARAM_YAML_EV_SEQ_START,
    VPARAM_YAML_EV_SEQ_END,
    VPARAM_YAML_EV_SCALAR,
    VPARAM_YAML_EV_OTHER
};

enum { VPARAM_YAML_NODE_SCALAR = 1, VPARAM_YAML_NODE_MAP = 2, VPARAM_YAML_NODE_SEQ = 3 };

/**
 * @brief One event from a parameter document.
 *
 * @p text points at bytes owned by the parser. It is valid until the next
 * pull or until the parser is closed.
 */
typedef struct vparam_yaml_token {
    vuint32_t type;
    const char *text;
    vuint64_t len;
} vparam_yaml_token_t;

/**
 * @brief One node of a parsed document.
 *
 * The parser owns @p key, @p text, and @p child. A map entry keeps its key on
 * the node. A scalar keeps its bytes in @p text. A map or a sequence keeps its
 * entries in @p child. @p child_cap is the room in that array.
 */
typedef struct vparam_yaml_node {
    vuint32_t kind;
    char *key;
    vuint64_t key_len;
    char *text;
    vuint64_t text_len;
    struct vparam_yaml_node *child;
    vuint32_t child_count;
    vuint32_t child_cap;
} vparam_yaml_node_t;

typedef struct vparam_yaml_parser vparam_yaml_parser_t;

/**
 * @brief Read one regular file into a new buffer.
 *
 * @param[in]  path File path.
 * @param[out] out  Bytes. The caller frees them.
 * @param[out] len  Length of @p out.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_read_file(const char *path, vuint8_t **out, vuint64_t *len);

/**
 * @brief Open a parser over @p bytes.
 *
 * @p bytes must remain valid until vparam_yaml_close.
 *
 * @param[in]  bytes  Document bytes.
 * @param[in]  len    Length of @p bytes.
 * @param[out] parser Parser. The caller closes it.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_open(const vuint8_t *bytes, vuint64_t len, vparam_yaml_parser_t **parser);

/**
 * @brief Read the next event into @p token.
 *
 * An anchor, a tag, or a second document is rejected.
 *
 * @param[in,out] parser Open parser.
 * @param[out]    token  Event just read.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_pull(vparam_yaml_parser_t *parser, vparam_yaml_token_t *token);

/**
 * @brief Release @p parser.
 *
 * @param[in] parser Parser from vparam_yaml_open, or NULL.
 */
void vparam_yaml_close(vparam_yaml_parser_t *parser);

/**
 * @brief Parse @p bytes into a document tree.
 *
 * The tree does not know a descriptor. Nested mappings and sequence entries are
 * all kept. Depth above 10 is rejected. The caller frees @p out with
 * vparam_yaml_tree_free.
 *
 * @param[in]  bytes Document bytes.
 * @param[in]  len   Length of @p bytes.
 * @param[out] out   Root node. NULL on failure.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_parse_document(const vuint8_t *bytes, vuint64_t len,
                                      vparam_yaml_node_t **out);

/**
 * @brief Release a tree from vparam_yaml_parse_document.
 *
 * @param[in] node Root node, or NULL.
 */
void vparam_yaml_tree_free(vparam_yaml_node_t *node);

#ifdef __cplusplus
}
#endif

#endif /* PARAMS_YAML_H */
