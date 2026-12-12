/*
 * Copyright (C) 2026 LTBH Vedam project
 *
 * SPDX-License-Identifier: AGPL-3.0-only
 * A changed copy of Vedam is not called Vedam.
 * An application that only calls Vedam keeps its own license. See LICENSE.
 */
#include "yaml.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <unistd.h>
#include <yaml.h>

/* Nested mappings and sequences. The root counts. Deeper than this is rejected. */
enum { DEPTH_MAX = 10 };

/* First room for the entries of one mapping or sequence. The array grows. */
enum { CHILD_FIRST = 4 };

struct vparam_yaml_parser {
    yaml_parser_t parser;
    yaml_event_t event;
    int have;
    int documents;
};

struct cursor {
    struct vparam_yaml_parser *parser;
    vparam_yaml_token_t token;
};

/**
 * @brief Return non-zero when @p ev is an anchor, an alias, a tag, or a tag directive.
 *
 * @param[in] ev Event just read
 * @return Non-zero when the event is rejected.
 */
static int rejects_event(const yaml_event_t *ev)
{
    switch (ev->type) {
    case YAML_ALIAS_EVENT:
        return 1;
    case YAML_SCALAR_EVENT:
        if (ev->data.scalar.anchor != NULL) {
            return 1;
        }
        if (ev->data.scalar.plain_implicit == 0 && ev->data.scalar.quoted_implicit == 0) {
            return 1;
        }
        return 0;
    case YAML_MAPPING_START_EVENT:
        if (ev->data.mapping_start.anchor != NULL || ev->data.mapping_start.implicit == 0) {
            return 1;
        }
        return 0;
    case YAML_SEQUENCE_START_EVENT:
        if (ev->data.sequence_start.anchor != NULL || ev->data.sequence_start.implicit == 0) {
            return 1;
        }
        return 0;
    case YAML_DOCUMENT_START_EVENT:
        if (ev->data.document_start.tag_directives.start !=
            ev->data.document_start.tag_directives.end) {
            return 1;
        }
        return 0;
    default:
        return 0;
    }
}

/**
 * @brief Map one parser event onto a parameter event.
 *
 * @param[in] ev Event just read
 * @return VPARAM_YAML_EV_* value.
 */
static vuint32_t classify_event(const yaml_event_t *ev)
{
    switch (ev->type) {
    case YAML_STREAM_START_EVENT:
        return VPARAM_YAML_EV_STREAM_START;
    case YAML_STREAM_END_EVENT:
        return VPARAM_YAML_EV_STREAM_END;
    case YAML_DOCUMENT_START_EVENT:
        return VPARAM_YAML_EV_DOC_START;
    case YAML_DOCUMENT_END_EVENT:
        return VPARAM_YAML_EV_DOC_END;
    case YAML_MAPPING_START_EVENT:
        return VPARAM_YAML_EV_MAP_START;
    case YAML_MAPPING_END_EVENT:
        return VPARAM_YAML_EV_MAP_END;
    case YAML_SEQUENCE_START_EVENT:
        return VPARAM_YAML_EV_SEQ_START;
    case YAML_SEQUENCE_END_EVENT:
        return VPARAM_YAML_EV_SEQ_END;
    case YAML_SCALAR_EVENT:
        return VPARAM_YAML_EV_SCALAR;
    default:
        return VPARAM_YAML_EV_OTHER;
    }
}

/**
 * @brief Read one regular file into a new buffer.
 *
 * @param[in]  path File path.
 * @param[out] out  Bytes. The caller frees them.
 * @param[out] len  Length of @p out.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_read_file(const char *path, vuint8_t **out, vuint64_t *len)
{
    struct stat st;
    vuint8_t *buf = NULL;
    vuint64_t got = 0;
    vuint64_t total;
    ssize_t nread;
    int fd;

    if (path == NULL || out == NULL || len == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (fstat(fd, &st) != 0 || S_ISREG(st.st_mode) == 0 || st.st_size <= 0) {
        close(fd);
        return V_STATUS_INVALID_PARAMETER;
    }
    if ((uintmax_t)st.st_size > (uintmax_t)SIZE_MAX) {
        close(fd);
        return V_STATUS_NO_MEMORY;
    }
    total = (vuint64_t)st.st_size;
    buf = vplatform_calloc(1, total);
    if (buf == NULL) {
        close(fd);
        return V_STATUS_NO_MEMORY;
    }
    while (got < total) {
        nread = read(fd, buf + got, total - got);
        if (nread < 0) {
            if (errno == EINTR) {
                continue;
            }
            vplatform_free(buf);
            close(fd);
            return V_STATUS_INVALID_PARAMETER;
        }
        if (nread == 0) {
            vplatform_free(buf);
            close(fd);
            return V_STATUS_INVALID_PARAMETER;
        }
        got += (vuint64_t)nread;
    }
    close(fd);
    *out = buf;
    *len = got;
    return V_STATUS_SUCCESS;
}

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
v_status_t vparam_yaml_open(const vuint8_t *bytes, vuint64_t len,
                            struct vparam_yaml_parser **parser)
{
    struct vparam_yaml_parser *cur;

    if (bytes == NULL || parser == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    cur = vplatform_calloc(1, sizeof(*cur));
    if (cur == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    if (yaml_parser_initialize(&cur->parser) == 0) {
        vplatform_free(cur);
        return V_STATUS_INVALID_PARAMETER;
    }
    yaml_parser_set_input_string(&cur->parser, bytes, len);
    *parser = cur;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Read the next event into @p token.
 *
 * An anchor, a tag, or a second document is rejected.
 *
 * @param[in,out] parser Open parser.
 * @param[out]    token  Event just read.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
v_status_t vparam_yaml_pull(struct vparam_yaml_parser *parser, vparam_yaml_token_t *token)
{
    if (parser == NULL || token == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    token->type = VPARAM_YAML_EV_OTHER;
    token->text = NULL;
    token->len = 0;
    if (parser->have != 0) {
        yaml_event_delete(&parser->event);
        parser->have = 0;
    }
    if (yaml_parser_parse(&parser->parser, &parser->event) == 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    parser->have = 1;
    if (rejects_event(&parser->event) != 0) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (parser->event.type == YAML_DOCUMENT_START_EVENT) {
        if (parser->documents >= 1) {
            return V_STATUS_INVALID_PARAMETER;
        }
        parser->documents++;
    }
    token->type = classify_event(&parser->event);
    if (parser->event.type == YAML_SCALAR_EVENT) {
        token->text = (const char *)parser->event.data.scalar.value;
        token->len = parser->event.data.scalar.length;
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Release @p parser.
 *
 * @param[in] parser Parser from vparam_yaml_open, or NULL.
 */
void vparam_yaml_close(struct vparam_yaml_parser *parser)
{
    if (parser == NULL) {
        return;
    }
    if (parser->have != 0) {
        yaml_event_delete(&parser->event);
    }
    yaml_parser_delete(&parser->parser);
    vplatform_free(parser);
}

/**
 * @brief Read the next event into @p cur.
 *
 * @param[in,out] cur Parser cursor
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t pull(struct cursor *cur)
{
    return vparam_yaml_pull(cur->parser, &cur->token);
}

/**
 * @brief Copy @p len bytes into a new buffer with a trailing NUL.
 *
 * @param[in]  text Source bytes. NULL is an empty scalar.
 * @param[in]  len  Length of @p text.
 * @param[out] out  New buffer. The caller frees it.
 * @param[out] nout Length stored, not counting the NUL.
 * @return V_STATUS_SUCCESS, or V_STATUS_NO_MEMORY.
 */
static v_status_t copy_bytes(const char *text, vuint64_t len, char **out, vuint64_t *nout)
{
    char *buf;

    if (len >= (vuint64_t)SIZE_MAX) {
        return V_STATUS_NO_MEMORY;
    }
    buf = vplatform_calloc(1, len + 1);
    if (buf == NULL) {
        return V_STATUS_NO_MEMORY;
    }
    if (text != NULL && len > 0) {
        vplatform_memcpy(buf, text, len);
    }
    buf[len] = '\0';
    *out = buf;
    *nout = len;
    return V_STATUS_SUCCESS;
}

/**
 * @brief Release the bytes owned by @p node. The node itself stays.
 *
 * @param[in,out] node Node, or NULL.
 */
static void free_node(vparam_yaml_node_t *node)
{
    vuint32_t i;

    if (node == NULL) {
        return;
    }
    for (i = 0; i < node->child_count; i++) {
        free_node(&node->child[i]);
    }
    vplatform_free(node->child);
    vplatform_free(node->key);
    vplatform_free(node->text);
    node->child = NULL;
    node->key = NULL;
    node->text = NULL;
    node->child_count = 0;
    node->child_cap = 0;
}

/**
 * @brief Release a tree from vparam_yaml_parse_document.
 *
 * @param[in] node Root node, or NULL.
 */
void vparam_yaml_tree_free(vparam_yaml_node_t *node)
{
    if (node == NULL) {
        return;
    }
    free_node(node);
    vplatform_free(node);
}

/**
 * @brief Append one zeroed entry to @p parent.
 *
 * @param[in,out] parent Map or sequence being filled.
 * @param[out]    out    The new entry.
 * @return V_STATUS_SUCCESS, or V_STATUS_NO_MEMORY.
 */
static v_status_t add_child(vparam_yaml_node_t *parent, vparam_yaml_node_t **out)
{
    vparam_yaml_node_t *grown;
    vuint32_t cap;

    if (parent->child_count == parent->child_cap) {
        if (parent->child_cap == 0) {
            cap = CHILD_FIRST;
        } else if (parent->child_cap > (UINT32_MAX / 2)) {
            return V_STATUS_NO_MEMORY;
        } else {
            cap = parent->child_cap * 2;
        }
        if ((vuint64_t)cap > (vuint64_t)SIZE_MAX / (vuint64_t)sizeof(*grown)) {
            return V_STATUS_NO_MEMORY;
        }
        grown = vplatform_calloc(cap, sizeof(*grown));
        if (grown == NULL) {
            return V_STATUS_NO_MEMORY;
        }
        if (parent->child_count > 0) {
            vplatform_memcpy(grown, parent->child,
                             (vuint64_t)parent->child_count * (vuint64_t)sizeof(*grown));
        }
        vplatform_free(parent->child);
        parent->child = grown;
        parent->child_cap = cap;
    }
    *out = &parent->child[parent->child_count];
    parent->child_count++;
    return V_STATUS_SUCCESS;
}

static v_status_t parse_value(struct cursor *cur, vparam_yaml_node_t *node, int depth);

/**
 * @brief Read every entry of the mapping that @p cur has just opened.
 *
 * @param[in,out] cur   Parser cursor. The current event is the mapping start.
 * @param[in,out] node  Mapping node.
 * @param[in]     depth Depth of @p node. The root is 1.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_map(struct cursor *cur, vparam_yaml_node_t *node, int depth)
{
    v_status_t st;

    st = pull(cur);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    while (cur->token.type != VPARAM_YAML_EV_MAP_END) {
        vparam_yaml_node_t *child = NULL;
        const char *key;
        vuint64_t key_len;

        if (cur->token.type != VPARAM_YAML_EV_SCALAR) {
            return V_STATUS_INVALID_PARAMETER;
        }
        key = cur->token.text;
        key_len = cur->token.len;
        if (key_len > 0 && key == NULL) {
            return V_STATUS_INVALID_PARAMETER;
        }
        if (key != NULL && key_len == 2 && key[0] == '<' && key[1] == '<') {
            return V_STATUS_INVALID_PARAMETER;
        }
        st = add_child(node, &child);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = copy_bytes(key, key_len, &child->key, &child->key_len);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = pull(cur);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = parse_value(cur, child, depth + 1);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = pull(cur);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Read every entry of the sequence that @p cur has just opened.
 *
 * @param[in,out] cur   Parser cursor. The current event is the sequence start.
 * @param[in,out] node  Sequence node.
 * @param[in]     depth Depth of @p node. The root is 1.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_seq(struct cursor *cur, vparam_yaml_node_t *node, int depth)
{
    v_status_t st;

    st = pull(cur);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    while (cur->token.type != VPARAM_YAML_EV_SEQ_END) {
        vparam_yaml_node_t *child = NULL;

        st = add_child(node, &child);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = parse_value(cur, child, depth + 1);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
        st = pull(cur);
        if (st != V_STATUS_SUCCESS) {
            return st;
        }
    }
    return V_STATUS_SUCCESS;
}

/**
 * @brief Store the value at the current event into @p node.
 *
 * @param[in,out] cur   Parser cursor.
 * @param[in,out] node  Node being filled.
 * @param[in]     depth Depth of a mapping or sequence. A scalar does not add one.
 * @return V_STATUS_SUCCESS, V_STATUS_NO_MEMORY, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t parse_value(struct cursor *cur, vparam_yaml_node_t *node, int depth)
{
    if (cur->token.type == VPARAM_YAML_EV_SCALAR) {
        node->kind = VPARAM_YAML_NODE_SCALAR;
        return copy_bytes(cur->token.text, cur->token.len, &node->text, &node->text_len);
    }
    if (depth > DEPTH_MAX) {
        return V_STATUS_INVALID_PARAMETER;
    }
    if (cur->token.type == VPARAM_YAML_EV_MAP_START) {
        node->kind = VPARAM_YAML_NODE_MAP;
        return parse_map(cur, node, depth);
    }
    if (cur->token.type == VPARAM_YAML_EV_SEQ_START) {
        node->kind = VPARAM_YAML_NODE_SEQ;
        return parse_seq(cur, node, depth);
    }
    return V_STATUS_INVALID_PARAMETER;
}

/**
 * @brief Require the next event to be @p type.
 *
 * @param[in,out] cur  Parser cursor.
 * @param[in]     type Expected VPARAM_YAML_EV_* value.
 * @return V_STATUS_SUCCESS, or V_STATUS_INVALID_PARAMETER.
 */
static v_status_t pull_type(struct cursor *cur, vuint32_t type)
{
    v_status_t st;

    st = pull(cur);
    if (st != V_STATUS_SUCCESS || cur->token.type != type) {
        return V_STATUS_INVALID_PARAMETER;
    }
    return V_STATUS_SUCCESS;
}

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
                                      vparam_yaml_node_t **out)
{
    struct vparam_yaml_parser *parser = NULL;
    vparam_yaml_node_t *root = NULL;
    struct cursor cur;
    v_status_t st;

    if (bytes == NULL || out == NULL) {
        return V_STATUS_INVALID_PARAMETER;
    }
    *out = NULL;
    st = vparam_yaml_open(bytes, len, &parser);
    if (st != V_STATUS_SUCCESS) {
        return st;
    }
    root = vplatform_calloc(1, sizeof(*root));
    if (root == NULL) {
        vparam_yaml_close(parser);
        return V_STATUS_NO_MEMORY;
    }
    vplatform_memset(&cur, 0, sizeof(cur));
    cur.parser = parser;
    st = pull_type(&cur, VPARAM_YAML_EV_STREAM_START);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    st = pull_type(&cur, VPARAM_YAML_EV_DOC_START);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    st = pull(&cur);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    st = parse_value(&cur, root, 1);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    st = pull_type(&cur, VPARAM_YAML_EV_DOC_END);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    st = pull_type(&cur, VPARAM_YAML_EV_STREAM_END);
    if (st != V_STATUS_SUCCESS) {
        goto out_free;
    }
    *out = root;
    root = NULL;
out_free:
    vparam_yaml_tree_free(root);
    vparam_yaml_close(parser);
    return st;
}
