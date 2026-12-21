#include <mm/kheap.h>

#include "../internal/parser.h"
#include "../internal/stream.h"
#include "../internal/namespace.h"

bool aml_namespace_parse_region(aml_stream_t *s, aml_node_t **out_node) {
	char regionName[ACPI_NODE_NAME_MAX] = {0};
    if (!aml_parse_name_string(s, regionName, ACPI_NODE_NAME_MAX)) return false;

    uint8_t space_byte;
    if (!aml_stream_consume_u8(s, &space_byte)) return false;

    aml_object_t offset_obj = {0};
    aml_object_t length_obj = {0};

    if (!aml_parse_object(s, &offset_obj)) return false;
    if (!aml_parse_object(s, &length_obj)) return false;

    uint64_t offset = (offset_obj.type == AML_OBJ_TYPE_INTEGER) ? offset_obj.integer : 0;
    uint64_t length = (length_obj.type == AML_OBJ_TYPE_INTEGER) ? length_obj.integer : 0;

    if (offset_obj.type == AML_OBJ_TYPE_STRING && offset_obj.string) {
        kfree((void*)offset_obj.string);
    }
    if (length_obj.type == AML_OBJ_TYPE_STRING && length_obj.string) {
        kfree((void*)length_obj.string);
    }

    if(out_node){
        aml_node_t *region_node = aml_namespace_create_node(regionName);
        if (!region_node) return false;

        region_node->object.type = AML_OBJ_TYPE_REGION;
        region_node->object.region.space_byte = space_byte;
        region_node->object.region.offset = offset;
        region_node->object.region.length = length;

        *out_node = region_node;
    }

    return true;
}