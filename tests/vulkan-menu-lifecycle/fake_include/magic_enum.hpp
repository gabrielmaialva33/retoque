#pragma once
// Fallback for host-only checkouts. LOG_ERROR drops its arguments, including enum_name(result).
// Deliberately provide no API: any use outside fake logging must still fail to compile.
