#pragma once

/* Native ROSP/1 wire constants; not a WASM import or ABI. */
#define ROSP_VERSION "ROSP/1"
#define ROSP_STX 0x02
#define ROSP_LF 0x0a
#define ROSP_SID_LEN 16
#define ROSP_CODE_LEN 6
#define ROSP_BODY_MAX 120
#define ROSP_FRAME_MAX 192
#define ROSP_FRAME_MS 500u
#define ROSP_PAIR_MS 60000u
#define ROSP_STATUS_MS 2000u
#define ROSP_RETRIES 2u
