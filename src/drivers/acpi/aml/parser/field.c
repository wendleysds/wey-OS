#include "../internal/parser.h"
#include "../internal/stream.h"
#include "../internal/namespace.h"

enum {
    AML_FIELD_RESERVED        = 0x00,
    AML_FIELD_ACCESS          = 0x01,
    AML_FIELD_CONNECT         = 0x02,
    AML_FIELD_EXTENDED_ACCESS = 0x03,
    AML_OP_BUFFER             = 0x11
};

static bool aml_stream_skip(aml_stream_t *s, size_t count) {
    if (!aml_stream_has_bytes(s, count)) {
        return false;
    }
    s->curr += count;
    return true;
}

static bool parse_connect_field(aml_stream_t *s) {
    if (!aml_stream_has_bytes(s, 1)) {
        return false;
    }
    if (*s->curr == AML_OP_BUFFER) {
        aml_object_t dummy = {0};
        return aml_parse_object(s, &dummy);
    }
    return aml_parse_name_string(s, NULL, 0);
}


static bool parse_named_field(
    aml_stream_t *s, aml_node_t *region_node,
    uint8_t field_flags, uint32_t *bit_offset,
    aml_node_t **out_list
) {
    char name[5] = {0};
    if (!aml_parse_name_segment(s, name)) {
        return false;
    }

    uint32_t bit_count = 0;
    if (!aml_parse_pkg_length(s, &bit_count)) {
        return false;
    }

    if (out_list) {
        aml_node_t *field_node = aml_namespace_create_node(name);
        if (!field_node) {
            return false;
        }
        field_node->object.type = AML_OBJ_TYPE_FIELD;
        field_node->object.field.region = region_node;
        field_node->object.field.bit_offset = *bit_offset;
        field_node->object.field.bit_length = bit_count;
        field_node->object.field.flags = field_flags;

        field_node->peer = *out_list;
        *out_list = field_node;
    }

    *bit_offset += bit_count;
    return true;
}

static bool parse_field_element(aml_stream_t *s, aml_node_t *region_node, uint8_t field_flags, uint32_t *bit_offset, aml_node_t **out_node) {
    uint8_t tag = *s->curr;

    switch (tag) {
        case AML_FIELD_RESERVED: {
            aml_stream_consume_u8(s, NULL);
            uint32_t bit_count = 0;
            if (!aml_parse_pkg_length(s, &bit_count)) {
                return false;
            }
            *bit_offset += bit_count;
            return true;
        }

        case AML_FIELD_ACCESS:
            aml_stream_consume_u8(s, NULL);
            return aml_stream_skip(s, 2);

        case AML_FIELD_CONNECT:
            aml_stream_consume_u8(s, NULL);
            return parse_connect_field(s);

        case AML_FIELD_EXTENDED_ACCESS:
            aml_stream_consume_u8(s, NULL);
            return aml_stream_skip(s, 3);

        default:
            return parse_named_field(s, region_node, field_flags, bit_offset, out_node);
    }
}

static void aml_node_list_free(aml_node_t *list) {
    while (list) {
        aml_node_t *next = list->peer;
        list->peer = NULL;
        aml_namespace_delete_node(list);
        list = next;
    }
}

bool aml_namespace_parse_field(aml_stream_t *s, aml_node_t *scope, aml_node_t **out_list) {
    const uint8_t *pkg_start = s->curr;
    uint32_t pkg_len = 0;
    if (!aml_parse_pkg_length(s, &pkg_len)) {
        return false;
    }

    if (pkg_len < (size_t)(s->curr - pkg_start)){
        return false;
    }

    if (pkg_len > (size_t)(s->end - pkg_start) ) {
        return false;
    }
    const uint8_t *field_end = pkg_start + pkg_len;

    char region_path[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, region_path, sizeof(region_path))) {
        return false;
    }

    uint8_t field_flags = 0;
    if (!aml_stream_consume_u8(s, &field_flags)) {
        return false;
    }

    aml_node_t *region_node = aml_namespace_lookup(scope, region_path);
    aml_node_t *local_list = NULL;
    uint32_t current_bit_offset = 0;

    while (s->curr < field_end) {
        if (!parse_field_element(
                s, region_node,
                field_flags,
                &current_bit_offset,
                out_list ? &local_list : NULL
            )) {
            aml_node_list_free(local_list);
            return false;
        }

        if (s->curr > field_end){
            aml_node_list_free(local_list);
            return false;
        }
    }

    if (out_list) {
        *out_list = local_list;
    }

    s->curr = field_end;
    return true;
}