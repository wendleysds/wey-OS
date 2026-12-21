#include <kernel/printk.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "internal/parser.h"
#include "internal/namespace.h"

static bool acpi_populate_device(aml_node_t* dev){
	if(dev->object.type != AML_OBJ_TYPE_DEVICE) return false;

	aml_node_t *child = dev->child;
	while(child){
		if (strcmp(child->name, "_HID") == 0) {
			if (child->object.type == AML_OBJ_TYPE_INTEGER)
				aml_parse_eisa_id(child->object.integer, dev->object.device.hid);
			else if (child->object.type == AML_OBJ_TYPE_STRING)
				strncpy(dev->object.device.hid, child->object.string, 9);
		} else if (strcmp(child->name, "_CID") == 0) {
			if (child->object.type == AML_OBJ_TYPE_INTEGER)
				aml_parse_eisa_id(child->object.integer, dev->object.device.cid);
			else if (child->object.type == AML_OBJ_TYPE_STRING)
				strncpy(dev->object.device.cid, child->object.string, 9);
		} else if (strcmp(child->name, "_CRS") == 0){
			if (child->object.type == AML_OBJ_TYPE_BUFFER) {
				aml_stream_t s = {
					.curr = child->object.buffer.data,
					.end = child->object.buffer.data + child->object.buffer.length,
					.start = child->object.buffer.data
				};

				if (!aml_parse_crs_buffer(&s, &dev->object)) {
					pr_err("Failed to parse CRS buffer for device %s\n", dev->name);
				}
			} else if (child->object.type == AML_OBJ_TYPE_METHOD) {
				// Not supported
			}
		}

		child = child->peer;
	}

	return true;
}

static void acpi_populate_devices_recursive(aml_node_t *node) {
    if (!node) return;

    if (node->object.type == AML_OBJ_TYPE_DEVICE) {
        acpi_populate_device(node);
    }

    acpi_populate_devices_recursive(node->child);
    acpi_populate_devices_recursive(node->peer);
}

int acpi_load_namespace(const uint8_t *aml, size_t length) {
    aml_namespace_root_node = aml_namespace_create_node("\\");
    if (!aml_namespace_root_node) return 1;

    int ret = aml_namespace_parse_scope(aml_namespace_root_node, aml, length);
    if (ret < 0) {
        return ret;
    }

    acpi_populate_devices_recursive(aml_namespace_root_node);
    return 0;
}

void acpi_unload_namespace(void) {
	aml_namespace_delete_node(aml_namespace_root_node);
	aml_namespace_root_node = NULL;
}

static void acpi_namespace_walk_recursive(aml_node_t *node, void (*callback)(aml_object_t*)){
	if(!node) return;

	callback(&node->object);

	acpi_namespace_walk_recursive(node->peer, callback);
	acpi_namespace_walk_recursive(node->child, callback);
}

void acpi_namespace_walk(void (*callback)(aml_object_t*)){
	acpi_namespace_walk_recursive(aml_namespace_root_node, callback);
}
