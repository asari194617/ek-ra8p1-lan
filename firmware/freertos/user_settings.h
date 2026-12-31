/* SPDX-License-Identifier: MIT */
#ifndef EK_RA8P1_WOLFSSL_SETTINGS_H
#define EK_RA8P1_WOLFSSL_SETTINGS_H

#define FREERTOS
/* The application uses wolfSSL from one task. It provides TCP I/O and
 * hardware entropy. wolfSSL allocations use the C runtime heap. */
#define SINGLE_THREADED
#define NO_WOLFSSL_MEMORY
#define WOLFSSL_USER_IO
#define WOLFSSL_NO_SOCK
#include "FreeRTOS.h"
#include "FreeRTOS_Sockets.h"
#define WOLFSSL_IP4 FREERTOS_AF_INET
#define WOLFSSL_IP6 FREERTOS_AF_INET6
#define XINET_PTON FreeRTOS_inet_pton
#define USER_CUSTOM_SNIFFX
#define NO_FILESYSTEM
#define NO_WOLFSSL_DIR
#define NO_WRITEV
#define NO_TIMEVAL
#define NO_DEV_RANDOM

#define CUSTOM_RAND_GENERATE_SEED ek_remote_board_seed
#define TIME_OVERRIDES
#define HAVE_TM_TYPE
#define XGMTIME gmtime_r
#define HAVE_TIME_T_TYPE
#define XTIME ek_remote_board_time
#include "ek_remote_freertos.h"

#define WOLFSSL_TLS13
#define NO_OLD_TLS
#define WOLFSSL_NO_TLS12
#define HAVE_TLS_EXTENSIONS
#define HAVE_SUPPORTED_CURVES
#define HAVE_ECC
#define ECC_USER_CURVES
#define HAVE_ECC256
#define HAVE_HKDF
#define HAVE_AESGCM
#define WOLFSSL_SHA384
#define WOLFSSL_SHA512
#define WOLFSSL_SHA3
#define WOLFSSL_SHAKE128
#define WOLFSSL_SHAKE256
#define WOLFSSL_HAVE_MLKEM
#define WOLFSSL_NO_ML_KEM_512
#define WOLFSSL_NO_ML_KEM_1024
#define WOLFSSL_TLS_NO_MLKEM_STANDALONE
#define WOLFSSL_PQC_HYBRIDS
#define WOLFSSL_HAVE_MLDSA
#define WOLFSSL_NO_ML_DSA_44
#define WOLFSSL_NO_ML_DSA_87

#define OPENSSL_EXTRA
#define KEEP_PEER_CERT
#define NO_SESSION_CACHE
#define NO_PSK
#define NO_RSA
#define NO_DH
#define NO_DSA
#define NO_DES3
#define NO_RC4
#define WOLFSSL_SMALL_STACK
#define TFM_TIMING_RESISTANT
#define ECC_TIMING_RESISTANT

#endif
