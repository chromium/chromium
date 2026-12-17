

/* this ALWAYS GENERATED file contains the IIDs and CLSIDs */

/* link this file in with the server and any clients */


 /* File created by MIDL compiler version 8.xx.xxxx */
/* at a redacted point in time
 */
/* Compiler settings for ../../chrome/windows_services/elevated_tracing_service/tracing_service_idl.idl:
    Oicf, W1, Zp8, env=Win64 (32b run), target_arch=AMD64 8.xx.xxxx 
    protocol : dce , ms_ext, c_ext, robust
    error checks: allocation ref bounds_check enum stub_data 
    VC __declspec() decoration level: 
         __declspec(uuid()), __declspec(selectany), __declspec(novtable)
         DECLSPEC_UUID(), MIDL_INTERFACE()
*/
/* @@MIDL_FILE_HEADING(  ) */

#pragma warning( disable: 4049 )  /* more than 64k source lines */


#ifdef __cplusplus
extern "C"{
#endif 


#include <rpc.h>
#include <rpcndr.h>

#ifdef _MIDL_USE_GUIDDEF_

#ifndef INITGUID
#define INITGUID
#include <guiddef.h>
#undef INITGUID
#else
#include <guiddef.h>
#endif

#define MIDL_DEFINE_GUID(type,name,l,w1,w2,b1,b2,b3,b4,b5,b6,b7,b8) \
        DEFINE_GUID(name,l,w1,w2,b1,b2,b3,b4,b5,b6,b7,b8)

#else // !_MIDL_USE_GUIDDEF_

#ifndef __IID_DEFINED__
#define __IID_DEFINED__

typedef struct _IID
{
    unsigned long x;
    unsigned short s1;
    unsigned short s2;
    unsigned char  c[8];
} IID;

#endif // __IID_DEFINED__

#ifndef CLSID_DEFINED
#define CLSID_DEFINED
typedef IID CLSID;
#endif // CLSID_DEFINED

#define MIDL_DEFINE_GUID(type,name,l,w1,w2,b1,b2,b3,b4,b5,b6,b7,b8) \
        EXTERN_C __declspec(selectany) const type name = {l,w1,w2,{b1,b2,b3,b4,b5,b6,b7,b8}}

#endif // !_MIDL_USE_GUIDDEF_

MIDL_DEFINE_GUID(IID, IID_ISystemTraceSession,0x65EA40A9,0x4ECB,0x4ED6,0x8F,0xA6,0xC8,0x3E,0xDF,0x5F,0x2D,0x14);


MIDL_DEFINE_GUID(IID, IID_ISystemTraceSessionChromium,0x1ECA5872,0x5F85,0x40F8,0xBF,0xDF,0x94,0xE0,0xEE,0x51,0xE4,0x9B);


MIDL_DEFINE_GUID(IID, IID_ISystemTraceSessionChrome,0xF99F1743,0xA378,0x48B2,0xBE,0x53,0x72,0x5B,0xBF,0x4F,0x18,0x8E);


MIDL_DEFINE_GUID(IID, IID_ISystemTraceSessionChromeBeta,0xA3447E1A,0xA35E,0x4226,0x97,0xB0,0x8E,0xC3,0x48,0xC7,0xCB,0x1D);


MIDL_DEFINE_GUID(IID, IID_ISystemTraceSessionChromeDev,0x0E984977,0x8C36,0x4AB1,0xA4,0x5D,0x12,0x2C,0xFD,0xDB,0xA5,0x21);


MIDL_DEFINE_GUID(IID, IID_ISystemTraceSessionChromeCanary,0xF1C4B1D8,0xB1F8,0x48BB,0xAE,0x0F,0xCF,0xC9,0x55,0x8A,0x60,0x3C);


MIDL_DEFINE_GUID(IID, LIBID_SystemTraceSessionLib,0xC9368104,0x11AE,0x4784,0x8C,0x2D,0x11,0x5C,0x5D,0x42,0x19,0x37);

#undef MIDL_DEFINE_GUID

#ifdef __cplusplus
}
#endif



