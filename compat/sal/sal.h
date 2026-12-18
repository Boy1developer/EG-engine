#pragma once
// Minimal SAL annotation shim for compilers without the Windows SDK.
// DirectXMath includes <sal.h> unconditionally; the annotations are
// documentation only, so they expand to nothing here.
#define _In_
#define _Out_
#define _Inout_
#define _In_z_
#define _In_opt_
#define _Out_opt_
#define _Inout_opt_
#define _In_reads_(...)
#define _In_reads_bytes_(...)
#define _In_reads_opt_(...)
#define _Out_writes_(...)
#define _Out_writes_bytes_(...)
#define _Out_writes_opt_(...)
#define _Out_writes_bytes_opt_(...)
#define _Success_(...)
#define _Use_decl_annotations_
#define _Check_return_
#define _Must_inspect_result_
#define _Post_invalid_
#define _Pre_notnull_
#define _Pre_maybenull_
#define _Analysis_assume_(...)
#define _Field_size_(...)
#define _Ret_maybenull_
#define _When_(...)
