/*
 * MSXPi mini-Tcl
 * ---------------
 * Implementacao propria e reduzida da API C do Tcl 9, contendo apenas o
 * subconjunto de funcoes que o nucleo do openMSX utiliza.  Nao e o Tcl real:
 * - objetos com contagem de referencia (string / int / double / lista / dict / bytes)
 * - interpretador simples (comandos, variaveis, traces, proc, if/while/foreach, expr)
 * - sem canais de I/O reais, sem eventos, sem bytecode.
 *
 * Isto permite compilar TclObject.cc e Interpreter.cc do openMSX sem
 * alteracoes, no ambiente bare-metal (Circle + newlib).
 */
#ifndef MSXPI_MINI_TCL_H
#define MSXPI_MINI_TCL_H

#include <stddef.h>
#include <stdint.h>

#define TCL_MAJOR_VERSION 9
#define TCL_MINOR_VERSION 0

#define TCL_OK       0
#define TCL_ERROR    1
#define TCL_RETURN   2
#define TCL_BREAK    3
#define TCL_CONTINUE 4

#define TCL_GLOBAL_ONLY      1
#define TCL_NAMESPACE_ONLY   2
#define TCL_APPEND_VALUE     4
#define TCL_LIST_ELEMENT     8
#define TCL_LEAVE_ERR_MSG    0x200

#define TCL_TRACE_READS      0x10
#define TCL_TRACE_WRITES     0x20
#define TCL_TRACE_UNSETS     0x40
#define TCL_TRACE_DESTROYED  0x80

#define TCL_EVAL_GLOBAL      0x020000
#define TCL_EVAL_DIRECT      0x040000

#define TCL_DONT_WAIT        (1<<1)
#define TCL_ALL_EVENTS       (~TCL_DONT_WAIT)

#define TCL_READABLE         (1<<1)
#define TCL_WRITABLE         (1<<2)
#define TCL_STDIN            (1<<1)
#define TCL_STDOUT           (1<<2)
#define TCL_STDERR           (1<<3)

#define TCL_CHANNEL_VERSION_5 ((Tcl_ChannelTypeVersion) 0x5)
#define TCL_CLOSE2PROC       ((Tcl_DriverCloseProc *)1)

#define TCL_TOKEN_WORD        1
#define TCL_TOKEN_SIMPLE_WORD 2
#define TCL_TOKEN_TEXT        4
#define TCL_TOKEN_BS          8
#define TCL_TOKEN_COMMAND     16
#define TCL_TOKEN_VARIABLE    32
#define TCL_TOKEN_SUB_EXPR    64
#define TCL_TOKEN_OPERATOR    128
#define TCL_TOKEN_EXPAND_WORD 256

#ifdef __cplusplus
extern "C" {
#endif

typedef void* ClientData;
typedef ptrdiff_t Tcl_Size;
typedef int64_t Tcl_WideInt;

typedef struct Tcl_Obj Tcl_Obj;          /* definido em minitcl.cpp */
typedef struct Tcl_Interp Tcl_Interp;    /* definido em minitcl.cpp */
typedef struct Tcl_Command_* Tcl_Command;
typedef struct Tcl_Channel_* Tcl_Channel;
typedef struct Tcl_Namespace Tcl_Namespace;
typedef struct Tcl_ChannelTypeVersion_* Tcl_ChannelTypeVersion;

typedef int  (Tcl_ObjCmdProc)(ClientData, Tcl_Interp*, int objc, Tcl_Obj* const objv[]);
typedef void (Tcl_CmdDeleteProc)(ClientData);
typedef char*(Tcl_VarTraceProc)(ClientData, Tcl_Interp*, const char* part1, const char* part2, int flags);

typedef int  (Tcl_DriverCloseProc)(ClientData, Tcl_Interp*);
typedef int  (Tcl_DriverInputProc)(ClientData, char* buf, int toRead, int* errorCodePtr);
typedef int  (Tcl_DriverOutputProc)(ClientData, const char* buf, int toWrite, int* errorCodePtr);
typedef int  (Tcl_DriverSeekProc)(ClientData, long offset, int mode, int* errorCodePtr);
typedef int  (Tcl_DriverSetOptionProc)(ClientData, Tcl_Interp*, const char*, const char*);
typedef int  (Tcl_DriverGetOptionProc)(ClientData, Tcl_Interp*, const char*, void*);
typedef void (Tcl_DriverWatchProc)(ClientData, int mask);
typedef int  (Tcl_DriverGetHandleProc)(ClientData, int direction, ClientData* handlePtr);
typedef int  (Tcl_DriverClose2Proc)(ClientData, Tcl_Interp*, int flags);
typedef int  (Tcl_DriverBlockModeProc)(ClientData, int mode);
typedef int  (Tcl_DriverFlushProc)(ClientData);
typedef int  (Tcl_DriverHandlerProc)(ClientData, int interestMask);
typedef long long (Tcl_DriverWideSeekProc)(ClientData, long long offset, int mode, int* errorCodePtr);
typedef void (Tcl_DriverThreadActionProc)(ClientData, int action);
typedef int  (Tcl_DriverTruncateProc)(ClientData, long long length);

typedef struct Tcl_ChannelType {
	const char* typeName;
	Tcl_ChannelTypeVersion version;
	Tcl_DriverCloseProc* closeProc;
	Tcl_DriverInputProc* inputProc;
	Tcl_DriverOutputProc* outputProc;
	Tcl_DriverSeekProc* seekProc;
	Tcl_DriverSetOptionProc* setOptionProc;
	Tcl_DriverGetOptionProc* getOptionProc;
	Tcl_DriverWatchProc* watchProc;
	Tcl_DriverGetHandleProc* getHandleProc;
	Tcl_DriverClose2Proc* close2Proc;
	Tcl_DriverBlockModeProc* blockModeProc;
	Tcl_DriverFlushProc* flushProc;
	Tcl_DriverHandlerProc* handlerProc;
	Tcl_DriverWideSeekProc* wideSeekProc;
	Tcl_DriverThreadActionProc* threadActionProc;
	Tcl_DriverTruncateProc* truncateProc;
} Tcl_ChannelType;

typedef struct Tcl_Token {
	int type;
	const char* start;
	Tcl_Size size;
	Tcl_Size numComponents;
} Tcl_Token;

#define NUM_STATIC_TOKENS 20
typedef struct Tcl_Parse {
	const char* commentStart;
	Tcl_Size commentSize;
	const char* commandStart;
	Tcl_Size commandSize;
	Tcl_Size numWords;
	Tcl_Token* tokenPtr;
	Tcl_Size numTokens;
	Tcl_Size tokensAvailable;
	int errorType;
	const char* string;
	const char* end;
	Tcl_Interp* interp;
	const char* term;
	int incomplete;
	Tcl_Token staticTokens[NUM_STATIC_TOKENS];
} Tcl_Parse;

/* --- objetos --- */
Tcl_Obj* Tcl_NewObj(void);
Tcl_Obj* Tcl_NewStringObj(const char* bytes, Tcl_Size length);
Tcl_Obj* Tcl_NewBooleanObj(int b);
Tcl_Obj* Tcl_NewIntObj(int i);
Tcl_Obj* Tcl_NewWideIntObj(Tcl_WideInt i);
Tcl_Obj* Tcl_NewDoubleObj(double d);
Tcl_Obj* Tcl_NewByteArrayObj(const unsigned char* bytes, Tcl_Size length);
Tcl_Obj* Tcl_NewListObj(Tcl_Size objc, Tcl_Obj* const objv[]);
Tcl_Obj* Tcl_NewDictObj(void);
Tcl_Obj* Tcl_DuplicateObj(Tcl_Obj* obj);

void Tcl_SetStringObj(Tcl_Obj* obj, const char* bytes, Tcl_Size length);
void Tcl_SetBooleanObj(Tcl_Obj* obj, int b);
void Tcl_SetIntObj(Tcl_Obj* obj, int i);
void Tcl_SetWideIntObj(Tcl_Obj* obj, Tcl_WideInt i);
void Tcl_SetDoubleObj(Tcl_Obj* obj, double d);
unsigned char* Tcl_SetByteArrayObj(Tcl_Obj* obj, const unsigned char* bytes, Tcl_Size length);

void Tcl_IncrRefCount(Tcl_Obj* obj);
void Tcl_DecrRefCount(Tcl_Obj* obj);
int  Tcl_IsShared(Tcl_Obj* obj);

char* Tcl_GetStringFromObj(Tcl_Obj* obj, Tcl_Size* lengthPtr);
char* Tcl_GetString(Tcl_Obj* obj);
int Tcl_GetIntFromObj(Tcl_Interp*, Tcl_Obj*, int* intPtr);
int Tcl_GetWideIntFromObj(Tcl_Interp*, Tcl_Obj*, Tcl_WideInt* widePtr);
int Tcl_GetBooleanFromObj(Tcl_Interp*, Tcl_Obj*, int* boolPtr);
int Tcl_GetDoubleFromObj(Tcl_Interp*, Tcl_Obj*, double* doublePtr);
unsigned char* Tcl_GetByteArrayFromObj(Tcl_Obj*, Tcl_Size* lengthPtr);
unsigned char* Tcl_GetBytesFromObj(Tcl_Interp*, Tcl_Obj*, Tcl_Size* lengthPtr);

int Tcl_ListObjAppendElement(Tcl_Interp*, Tcl_Obj* list, Tcl_Obj* elem);
int Tcl_ListObjLength(Tcl_Interp*, Tcl_Obj* list, Tcl_Size* lengthPtr);
int Tcl_ListObjIndex(Tcl_Interp*, Tcl_Obj* list, Tcl_Size index, Tcl_Obj** objPtrPtr);
int Tcl_ListObjReplace(Tcl_Interp*, Tcl_Obj* list, Tcl_Size first, Tcl_Size count,
                       Tcl_Size objc, Tcl_Obj* const objv[]);
int Tcl_DictObjGet(Tcl_Interp*, Tcl_Obj* dict, Tcl_Obj* key, Tcl_Obj** valuePtrPtr);
int Tcl_DictObjPut(Tcl_Interp*, Tcl_Obj* dict, Tcl_Obj* key, Tcl_Obj* value);

/* --- interpretador --- */
Tcl_Interp* Tcl_CreateInterp(void);
void Tcl_DeleteInterp(Tcl_Interp*);
int  Tcl_InterpDeleted(Tcl_Interp*);
int  Tcl_Init(Tcl_Interp*);
void Tcl_Preserve(ClientData);
void Tcl_Release(ClientData);
void Tcl_Finalize(void);
void Tcl_FindExecutable(const char* argv0);
int  Tcl_SetSystemEncoding(Tcl_Interp*, const char* name);

Tcl_Command Tcl_CreateObjCommand(Tcl_Interp*, const char* name, Tcl_ObjCmdProc* proc,
                                 ClientData clientData, Tcl_CmdDeleteProc* deleteProc);
int  Tcl_DeleteCommandFromToken(Tcl_Interp*, Tcl_Command);
Tcl_Command Tcl_FindCommand(Tcl_Interp*, const char* name, Tcl_Namespace* ns, int flags);

int  Tcl_Eval(Tcl_Interp*, const char* script);
int  Tcl_EvalFile(Tcl_Interp*, const char* fileName);
int  Tcl_EvalObjEx(Tcl_Interp*, Tcl_Obj* obj, int flags);
int  Tcl_ExprObj(Tcl_Interp*, Tcl_Obj* obj, Tcl_Obj** resultPtrPtr);
int  Tcl_ExprBooleanObj(Tcl_Interp*, Tcl_Obj* obj, int* boolPtr);
int  Tcl_CommandComplete(const char* cmd);

Tcl_Obj* Tcl_GetObjResult(Tcl_Interp*);
void Tcl_SetObjResult(Tcl_Interp*, Tcl_Obj*);
const char* Tcl_GetStringResult(Tcl_Interp*);
void Tcl_WrongNumArgs(Tcl_Interp*, Tcl_Size objc, Tcl_Obj* const objv[], const char* message);

Tcl_Obj* Tcl_ObjSetVar2(Tcl_Interp*, Tcl_Obj* part1, Tcl_Obj* part2, Tcl_Obj* newValue, int flags);
Tcl_Obj* Tcl_ObjGetVar2(Tcl_Interp*, Tcl_Obj* part1, Tcl_Obj* part2, int flags);
int  Tcl_UnsetVar(Tcl_Interp*, const char* name, int flags);
int  Tcl_TraceVar(Tcl_Interp*, const char* name, int flags, Tcl_VarTraceProc* proc, ClientData cd);
void Tcl_UntraceVar(Tcl_Interp*, const char* name, int flags, Tcl_VarTraceProc* proc, ClientData cd);

/* --- eventos / canais (no-ops) --- */
int  Tcl_DoOneEvent(int flags);
void Tcl_ServiceAll(void);
Tcl_Channel Tcl_CreateChannel(const Tcl_ChannelType* type, const char* name, ClientData cd, int mask);
int  Tcl_SetChannelOption(Tcl_Interp*, Tcl_Channel, const char* optionName, const char* newValue);
void Tcl_SetStdChannel(Tcl_Channel, int type);

/* --- parser (usado so para realce de sintaxe no console) --- */
int  Tcl_ParseCommand(Tcl_Interp*, const char* start, Tcl_Size numBytes, int nested, Tcl_Parse* parsePtr);
int  Tcl_ParseExpr(Tcl_Interp*, const char* start, Tcl_Size numBytes, Tcl_Parse* parsePtr);
void Tcl_FreeParse(Tcl_Parse* parsePtr);

#ifdef __cplusplus
}
#endif

#endif
