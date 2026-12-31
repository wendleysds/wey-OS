#ifndef __AML_INTERNAL_DEBUG_H
#define __AML_INTERNAL_DEBUG_H

#include <kernel/printk.h>
#include "opcodes.h"

#define CONFIG_DEBUG_AML

#define AML_DEBUG_MSG_PREFIX "[AML Debug]"
#define AML_DEBUG_BUFFER_SIZE 64

#ifdef CONFIG_DEBUG_AML
const char *aml_opcode_to_string(enum aml_opcode opcode);
void aml_debug(const char *restrict fmt, ...);
#else
#define aml_debug(...) (void)0
#define aml_opcode_to_string(opcode) "" 
#endif

#endif