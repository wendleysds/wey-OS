#include <kernel/acpi/types.h>
#include <lib/string.h>
#include <mm/kheap.h>

#include "../internal/helpers.h"

aml_node_t *aml_namespace_root_node = NULL;

void aml_clean_object_contents(aml_object_t *obj) {
	if (!obj) return;

	acpi_resource_t *cur, *next;
	aml_object_t *pos, *n;

	switch (obj->type) {
		case AML_OBJ_TYPE_STRING:
			if (obj->string) {
				kfree((void*)obj->string);
			}
			break;

		case AML_OBJ_TYPE_PACKAGE:
			list_for_each_entry_safe(pos, n, &obj->package.list, node){
				list_remove(&pos->node);
				aml_clean_object_contents(pos);
				kfree(pos);
			}
			break;

		case AML_OBJ_TYPE_DEVICE: 
			cur = obj->device.resources;
			while (cur) {
				next = cur->next;
				kfree(cur);
				cur = next;
			}
			break;

		case AML_OBJ_TYPE_BUFFER: {
			kfree(obj->buffer.data);
			break;
		}

		default:
			break;
	}
}

bool aml_namespace_resolve_parent(
	aml_node_t *scope,
	const char *path,
	aml_node_t **out_parent,
	char *out_name,
	size_t out_size
) {
	if (!path || path[0] == '\0' || !aml_namespace_root_node) {
		return false;
	}

	const char *last_dot = strrchr(path, '.');
	if (last_dot) {
		size_t parent_len = (size_t)(last_dot - path);
		char parent_path[ACPI_NODE_NAME_MAX] = {0};
		if (parent_len >= sizeof(parent_path)) {
			return false;
		}
		memcpy(parent_path, path, parent_len);

		aml_node_t *parent = aml_namespace_get_or_create(scope, parent_path);
		if (!parent) {
			return false;
		}

		*out_parent = parent;
		strncpy(out_name, last_dot + 1, out_size - 1);
		out_name[out_size - 1] = '\0';
		return true;
	}

	const char *p = path;
	aml_node_t *curr = scope ? scope : aml_namespace_root_node;

	if (*p == '\\') {
		curr = aml_namespace_root_node;
		p++;
	} else {
		while (*p == '^') {
			curr = curr->parent ? curr->parent : aml_namespace_root_node;
			p++;
		}
	}

	if (*p == '\0') {
		return false;
	}

	*out_parent = curr;
	strncpy(out_name, p, out_size - 1);
	out_name[out_size - 1] = '\0';
	return true;
}

bool aml_namespace_insert_node(aml_node_t *node, aml_node_t *parent) {
	if (!node) {
		return false;
	}

	aml_node_t *target_parent = parent ? parent : aml_namespace_root_node;

	if (node->name[0] == '\\' || node->name[0] == '^' || strchr(node->name, '.') != NULL) {
		char clean_name[ACPI_NODE_NAME_MAX] = {0};

		if (!aml_namespace_resolve_parent(
			target_parent,
			node->name,
			&target_parent,
			clean_name,
			sizeof(clean_name)
		)) {
			return false;
		}

		strncpy(node->name, clean_name, ACPI_NODE_NAME_MAX - 1);
		node->name[ACPI_NODE_NAME_MAX - 1] = '\0';
	}

	node->parent = target_parent;
	node->peer = NULL;

	if (target_parent) {
		if (!target_parent->child) {
			target_parent->child = node;
		} else {
			aml_node_t *curr = target_parent->child;
			while (curr->peer) {
				curr = curr->peer;
			}
			curr->peer = node;
		}
	}

	return true;
}

void aml_namespace_delete_node(aml_node_t *node){
    if(!node) return;

    if(node->child)
        aml_namespace_delete_node(node->child);

    aml_node_t* peer = node->peer;
    if(peer)
        aml_namespace_delete_node(peer);

    aml_clean_object_contents(&node->object);
    
    kfree(node);
}

void aml_namespace_remove_node(aml_node_t *node) {
	if (!node) return;

	if (node->parent) {
		aml_node_t **pp = &node->parent->child;
		while (*pp) {
			if (*pp == node) {
				*pp = node->peer;
				break;
			}
			pp = &(*pp)->peer;
		}
		node->parent = NULL;
	}

	node->peer = NULL;
	aml_namespace_delete_node(node);
}

aml_node_t *aml_namespace_create_node(const char *name) {
	aml_node_t *node = (aml_node_t *)kzalloc(sizeof(aml_node_t));
	if (!node) {
		return NULL;
	}

	if (name) {
		strncpy(node->name, name, ACPI_NODE_NAME_MAX);
		node->name[ACPI_NODE_NAME_MAX - 1] = '\0';
		node->object.name = node->name;
	}
	
	return node;
}

static aml_node_t *aml_unwrap_alias(aml_node_t *node) {
    int depth = 0;
    while (node && node->object.type == AML_OBJ_TYPE_ALIAS && depth < 16) {
        node = node->object.alias.target;
        depth++;
    }
    return node;
}

aml_node_t *aml_namespace_find_child(aml_node_t *parent, const char *segment) {
	if (!parent || !segment) return NULL;

	aml_node_t *child = parent->child;
	while (child) {
		if (strncmp(child->name, segment, ACPI_NODE_NAME_MAX) == 0) {
			return child;
		}
		child = child->peer;
	}
	return NULL;
}

aml_node_t *aml_namespace_lookup(aml_node_t *scope, const char *path) {
	if (!path || path[0] == '\0' || !aml_namespace_root_node) {
		return NULL;
	}

	const char *p = path;
	aml_node_t *curr = scope ? scope : aml_namespace_root_node;
	bool allow_lexical_walk = true;

	if (*p == '\\') {
		curr = aml_namespace_root_node;
		allow_lexical_walk = false;
		p++;
		if (*p == '\0') {
			return aml_namespace_root_node;
		}
	}
	else if (*p == '^') {
		allow_lexical_walk = false;
		while (*p == '^') {
			if (curr->parent) {
				curr = curr->parent;
			} else {
				curr = aml_namespace_root_node;
			}
			p++;
		}
	}

	if (strchr(p, '.') != NULL) {
		allow_lexical_walk = false;
	}

	if (allow_lexical_walk) {
		char seg[ACPI_NODE_NAME_MAX];
		if (!aml_name_next_segment(&p, seg, sizeof(seg))) {
			return NULL;
		}

		aml_node_t *search = curr;
		while (search) {
			aml_node_t *found = aml_namespace_find_child(search, seg);
			if (found) {
				return aml_unwrap_alias(found);
			}
			search = search->parent;
		}
		return NULL;
	}

	char seg[ACPI_NODE_NAME_MAX];
	while (aml_name_next_segment(&p, seg, sizeof(seg))) {
		curr = aml_namespace_find_child(curr, seg);
		if (!curr) {
			return NULL;
		}
	}

	return aml_unwrap_alias(curr);
}
