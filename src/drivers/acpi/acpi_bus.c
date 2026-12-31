#include <kernel/acpi/types.h>
#include <kernel/device.h>
#include <kernel/resource.h>
#include <kernel/acpi.h>
#include <kernel/init.h>
#include <kernel/printk.h>

#include <device/acpi.h>

#include <mm/kheap.h>
#include <lib/string.h>
#include <def/errno.h>

#include "aml/internal/parser.h"
#include "aml/internal/namespace.h"
#include "aml/internal/interpreter.h"

static const struct acpi_device_id *acpi_match_id(
    const struct acpi_device *adev,
    const struct acpi_device_id *ids
){
    for (; ids->id[0] != '\0'; ids++) {
        if (adev->hid[0] != '\0' && strcmp(adev->hid, ids->id) == 0)
            return ids;
        if (adev->cid[0] != '\0' && strcmp(adev->cid, ids->id) == 0)
            return ids;
    }
    return NULL;
}

static int acpi_device_parse_crs(aml_node_t *node){
    if(node->object.type != AML_OBJ_TYPE_DEVICE) return -EINVAL;
    if(node->object.device.resources) return SUCCESS;

    aml_node_t *child = node->child;
	while(child){
        if (strcmp(child->name, "_CRS") != 0) {
            child = child->peer;
            continue;
        };

        if (child->object.type == AML_OBJ_TYPE_BUFFER) {
            aml_stream_t s = {
                .curr = child->object.buffer.data,
                .end = child->object.buffer.data + child->object.buffer.length,
                .start = child->object.buffer.data
            };

            if (!aml_parse_crs_buffer(&s, &node->object)) {
                pr_err("ACPI: %s: Failed to parse CRS buffer for device %s\n", node->name, child->name);
                return -EIO;
            }
        } else if (child->object.type == AML_OBJ_TYPE_METHOD) {
            aml_object_t res = {0};
            pr_debug("ACPI: %s: Evaluating method CRS\n", node->name);
            if (aml_eval_method(child, NULL, 0, &res) && res.type == AML_OBJ_TYPE_BUFFER) {
                aml_stream_t s = {
                    .curr  = res.buffer.data,
                    .end   = res.buffer.data + res.buffer.length,
                    .start = res.buffer.data
                };

                if (!aml_parse_crs_buffer(&s, &node->object)) {
                    pr_err("ACPI: %s: Failed to parse dynamic CRS\n", node->name);
                }
                aml_clean_object_contents(&res);
            }else{
                pr_err("ACPI: %s: Failed to evaluate method CRS\n", node->name);
                return -EIO;
            }
        } else {
            pr_err("ACPI: %s: Unsuported CRS type %d\n", node->name, child->object.type);
            return -ENOTSUP;
        }

        child = child->peer;
    }

    return SUCCESS;
}

void acpi_unregister_driver(struct acpi_driver *adrv)
{
    if (!adrv)
        return;
    driver_unregister(&adrv->driver);
}

/*
 * acpi_build_resources - Convert the ACPI-internal acpi_resource_t linked
 *   list into generic struct resource objects and attach them to dev via
 *   device_add_resource().
 *
 * Each struct resource is kzalloc'd here and lives for the device's lifetime.
 */
static void acpi_build_resources(struct device *dev, acpi_resource_t *list)
{
    for (acpi_resource_t *ar = list; ar; ar = ar->next) {
        struct resource *res = kzalloc(sizeof(struct resource));
        if (!res)
            return;

        switch (ar->type) {
        case ACPI_RESOURCE_TYPE_IO:
            res->type  = RESOURCE_TYPE_IO;
            res->flags = RESOURCE_FLAG_IO | RESOURCE_FLAG_READABLE |
                         RESOURCE_FLAG_WRITABLE;
            res->io.base  = ar->io.base;
            res->io.size  = ar->io.length;
            res->name  = "ACPI IO";
            break;

        case ACPI_RESOURCE_TYPE_MMIO:
            res->type  = RESOURCE_TYPE_MEMORY;
            res->flags = RESOURCE_FLAG_MMIO | RESOURCE_FLAG_READABLE |
                         (ar->mmio.writeable ? RESOURCE_FLAG_WRITABLE : 0);
            res->range.base  = ar->mmio.base;
            res->range.size  = ar->mmio.length;
            res->name  = "ACPI MMIO";
            break;

        case ACPI_RESOURCE_TYPE_IRQ:
            res->type  = RESOURCE_TYPE_IRQ;
            res->flags = 0;
            res->name  = "ACPI IRQ";
            res->irq = ar->irq_mask; // Mask
            break;

        default:
            kfree(res);
            continue;
        }

        device_add_resource(dev, res);
    }
}

static int acpi_bus_match(struct device *dev, struct device_driver *drv)
{
    struct acpi_device *adev = to_acpi_device(dev);
    struct acpi_driver *adrv = to_acpi_driver(drv);

    if (!adrv->id_table)
        return 0;

    int matched = acpi_match_id(adev, adrv->id_table) != NULL;

    if(matched){
        aml_node_t *node = adev->node;
        if (!node || node->object.type != AML_OBJ_TYPE_DEVICE)
            return 0;

        if(acpi_device_parse_crs(node)) return 0;
        acpi_build_resources(&adev->dev, node->object.device.resources);
    }

    return matched;
}

static struct bus_type acpi_bus_type = {
    .name = "acpi",
    .match = acpi_bus_match,
};

int acpi_register_driver(struct acpi_driver *adrv)
{
    if (!adrv || !adrv->id_table)
        return -EINVAL;

    adrv->driver.bus = &acpi_bus_type;

    driver_register(&adrv->driver);
    return 0;
}

int acpi_parse_device_resources(aml_node_t *node){
    return acpi_device_parse_crs(node);   
}

acpi_resource_t *acpi_node_get_resource(
    aml_node_t *node,
    acpi_resource_type_t type,
    unsigned int idx
){
    if(!acpi_node_is(node, AML_OBJ_TYPE_DEVICE)) return NULL;

    aml_object_t *obj = acpi_node_get_object(node);

    unsigned int n = 0;
	for (acpi_resource_t *r = obj->device.resources; r; r = r->next) {
		if (r->type == type) {
			if (n == idx)
				return r;
			n++;
		}
	}

    return NULL;
}

static void acpi_register_device(aml_node_t *node){
    aml_object_t *obj = &node->object;
    if (!obj || obj->type != AML_OBJ_TYPE_DEVICE)
        return;

    if (obj->device.hid[0] == '\0' && obj->device.cid[0] == '\0')
        return;

    struct acpi_device *adev = kzalloc(sizeof(struct acpi_device));
    if (!adev) {
        pr_crit("ACPI: failed to allocate acpi_device for %s\n",
               obj->device.hid[0] ? obj->device.hid : obj->device.cid);
        return;
    }

    strncpy(adev->hid, obj->device.hid, sizeof(adev->hid) - 1);
    strncpy(adev->cid, obj->device.cid, sizeof(adev->cid) - 1);

    device_initialize(&adev->dev);
    adev->dev.bus    = &acpi_bus_type;
    adev->dev.parent = NULL;
    adev->node = node;

    const char *name = adev->hid[0] ? adev->hid : adev->cid;
    adev->dev.name = strdup(name);
    if (!adev->dev.name) {
        kfree(adev);
        return;
    }

    int ret = device_register(&adev->dev);
    if (ret) {
        pr_err("ACPI: failed to register device %s (%d)\n", name, ret);
        kfree((void *)adev->dev.name);
        kfree(adev);
        return;
    }

    pr_info("ACPI: registered device %s (%s)", name, obj->name);
    if (adev->cid[0] && strcmp(adev->hid, adev->cid) != 0)
        pr_cont(" (CID: %s)", adev->cid);
    pr_cont("\n");
}

static __init void acpi_enumerate_devices(void){
	acpi_namespace_walk(acpi_register_device);
}

static __init int acpi_bus_init(void)
{
    bus_register(&acpi_bus_type);
    acpi_enumerate_devices();
    return 0;
}

arch_initcall(acpi_bus_init);