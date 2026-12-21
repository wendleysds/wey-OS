#include <lib/stdio.h>
#include "internal/debug.h"

#ifdef CONFIG_DEBUG_AML

void aml_debug(const char *restrict fmt, ...) {
    char buffer[AML_DEBUG_BUFFER_SIZE];

    va_list args;
    va_start(args, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);

    printk(KLOG_DEBUG AML_DEBUG_MSG_PREFIX " %s", buffer);
}

const char *aml_opcode_to_string(enum aml_opcode opcode) {
	if(opcode == ZeroOp)return "ZeroOp";
	else if(opcode == OneOp)return "OneOp";
	else if(opcode == AliasOp)return "AliasOp";
	else if(opcode == NameOp)return "NameOp";
	else if(opcode == BytePrefix)return "BytePrefix";
	else if(opcode == WordPrefix)return "WordPrefix";
	else if(opcode == DWordPrefix)return "DWordPrefix";
	else if(opcode == StringPrefix)return "StringPrefix";
	else if(opcode == QWordPrefix)return "QWordPrefix";
	else if(opcode == ScopeOp)return "ScopeOp";
	else if(opcode == BufferOp)return "BufferOp";
	else if(opcode == PackageOp)return "PackageOp";
	else if(opcode == VarPackageOp)return "VarPackageOp";
	else if(opcode == MethodOp)return "MethodOp";
	else if(opcode == ExternalOp)return "ExternalOp";
	else if(opcode == DualNamePrefix)return "DualNamePrefix";
	else if(opcode == MultiNamePrefix)return "MultiNamePrefix";
	else if(opcode == ExtOpPrefix)return "ExtOpPrefix";
	else if(opcode == MutexOp)return "MutexOp";
	else if(opcode == EventOp)return "EventOp";
	else if(opcode == CondRefOfOp)return "CondRefOfOp";
	else if(opcode == CreateFieldOp)return "CreateFieldOp";
	else if(opcode == LoadTableOp)return "LoadTableOp";
	else if(opcode == LoadOp)return "LoadOp";
	else if(opcode == StallOp)return "StallOp";
	else if(opcode == SleepOp)return "SleepOp";
	else if(opcode == AcquireOp)return "AcquireOp";
	else if(opcode == SignalOp)return "SignalOp";
	else if(opcode == WaitOp)return "WaitOp";
	else if(opcode == ResetOp)return "ResetOp";
	else if(opcode == ReleaseOp)return "ReleaseOp";
	else if(opcode == FromBCDOp)return "FromBCDOp";
	else if(opcode == ToBCD)return "ToBCD";
	else if(opcode == UnloadOp)return "UnloadOp";
	else if(opcode == RevisionOp)return "RevisionOp";
	else if(opcode == DebugOp)return "DebugOp";
	else if(opcode == FatalOp)return "FatalOp";
	else if(opcode == TimerOp)return "TimerOp";
	else if(opcode == OpRegionOp)return "OpRegionOp";
	else if(opcode == FieldOp)return "FieldOp";
	else if(opcode == DeviceOpList)return "DeviceOpList";
	else if(opcode == ProcessorOp)return "ProcessorOp";
	else if(opcode == PowerResOp)return "PowerResOp";
	else if(opcode == ThermalZoneOpList)return "ThermalZoneOpList";
	else if(opcode == IndexFieldOp)return "IndexFieldOp";
	else if(opcode == BankFieldOp)return "BankFieldOp";
	else if(opcode == DataRegionOp)return "DataRegionOp";
	else if(opcode == RootChar)return "RootChar";
	else if(opcode == ParentPrefixChar)return "ParentPrefixChar";
	else if(opcode == NameChar_Underscore)return "NameChar_Underscore";
	else if(opcode == Local0Op)return "Local0Op";
	else if(opcode == Local1Op)return "Local1Op";
	else if(opcode == Local2Op)return "Local2Op";
	else if(opcode == Local3Op)return "Local3Op";
	else if(opcode == Local4Op)return "Local4Op";
	else if(opcode == Local5Op)return "Local5Op";
	else if(opcode == Local6Op)return "Local6Op";
	else if(opcode == Local7Op)return "Local7Op";
	else if(opcode == Arg0Op)return "Arg0Op";
	else if(opcode == Arg1Op)return "Arg1Op";
	else if(opcode == Arg2Op)return "Arg2Op";
	else if(opcode == Arg3Op)return "Arg3Op";
	else if(opcode == Arg4Op)return "Arg4Op";
	else if(opcode == Arg5Op)return "Arg5Op";
	else if(opcode == Arg6Op)return "Arg6Op";
	else if(opcode == StoreOp)return "StoreOp";
	else if(opcode == RefOfOp)return "RefOfOp";
	else if(opcode == AddOp)return "AddOp";
	else if(opcode == ConcatOp)return "ConcatOp";
	else if(opcode == SubtractOp)return "SubtractOp";
	else if(opcode == IncrementOp)return "IncrementOp";
	else if(opcode == DecrementOp)return "DecrementOp";
	else if(opcode == MultiplyOp)return "MultiplyOp";
	else if(opcode == DivideOp)return "DivideOp";
	else if(opcode == ShiftLeftOp)return "ShiftLeftOp";
	else if(opcode == ShiftRightOp)return "ShiftRightOp";
	else if(opcode == AndOp)return "AndOp";
	else if(opcode == NandOp)return "NandOp";
	else if(opcode == OrOp)return "OrOp";
	else if(opcode == NorOp)return "NorOp";
	else if(opcode == XorOp)return "XorOp";
	else if(opcode == NotOp)return "NotOp";
	else if(opcode == FindSetLeftBitOp)return "FindSetLeftBitOp";
	else if(opcode == FindSetRightBitOp)return "FindSetRightBitOp";
	else if(opcode == DerefOfOp)return "DerefOfOp";
	else if(opcode == ConcatResOp)return "ConcatResOp";
	else if(opcode == ModOp)return "ModOp";
	else if(opcode == NotifyOp)return "NotifyOp";
	else if(opcode == SizeOfOp)return "SizeOfOp";
	else if(opcode == IndexOp)return "IndexOp";
	else if(opcode == MatchOp)return "MatchOp";
	else if(opcode == CreateDWordFieldOp)return "CreateDWordFieldOp";
	else if(opcode == CreateWordFieldOp)return "CreateWordFieldOp";
	else if(opcode == CreateByteFieldOp)return "CreateByteFieldOp";
	else if(opcode == CreateBitFieldOp)return "CreateBitFieldOp";
	else if(opcode == TypeOp)return "TypeOp";
	else if(opcode == CreateQWordFieldOp)return "CreateQWordFieldOp";
	else if(opcode == LandOp)return "LandOp";
	else if(opcode == LorOp)return "LorOp";
	else if(opcode == LnotOp)return "LnotOp";
	else if(opcode == LNotEqualOp)return "LNotEqualOp";
	else if(opcode == LLessEqualOp)return "LLessEqualOp";
	else if(opcode == LGreaterEqualOp)return "LGreaterEqualOp";
	else if(opcode == LEqualOp)return "LEqualOp";
	else if(opcode == LGreaterOp)return "LGreaterOp";
	else if(opcode == LLessOp)return "LLessOp";
	else if(opcode == ToBufferOp)return "ToBufferOp";
	else if(opcode == ToDecimalStringOp)return "ToDecimalStringOp";
	else if(opcode == ToHexStringOp)return "ToHexStringOp";
	else if(opcode == ToIntegerOp)return "ToIntegerOp";
	else if(opcode == ToStringOp)return "ToStringOp";
	else if(opcode == CopyObjectOp)return "CopyObjectOp";
	else if(opcode == MidOp)return "MidOp";
	else if(opcode == ContinueOp)return "ContinueOp";
	else if(opcode == IfOp)return "IfOp";
	else if(opcode == ElseOp)return "ElseOp";
	else if(opcode == WhileOp)return "WhileOp";
	else if(opcode == NoopOp)return "NoopOp";
	else if(opcode == ReturnOp)return "ReturnOp";
	else if(opcode == BreakOp)return "BreakOp";
	else if(opcode == BreakPointOp)return "BreakPointOp";
	else if(opcode == OnesOp)return "OnesOp";
	else if(opcode == DecodeFailed)return "DecodeFailed";
	else return "UnknownOp";
}

#endif