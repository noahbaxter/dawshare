/*
    Mbed TLS options DawShare needs that are off in the stock config.

    Applied globally via MBEDTLS_USER_CONFIG_FILE so every translation unit that
    sees an Mbed TLS header agrees on the layout. Compiling libdatachannel
    against a different config than Mbed TLS itself was built with would be an
    ABI mismatch, not a compile error, so this must not be per-target.
*/

#pragma once

/* WebRTC keys SRTP off the DTLS handshake. Without this, libdatachannel's
   dtlssrtptransport.cpp does not compile: no mbedtls_ssl_srtp_profile, no
   mbedtls_dtls_srtp_info. */
#define MBEDTLS_SSL_DTLS_SRTP
