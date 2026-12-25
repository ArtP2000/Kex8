Schannex: a Schannel implementation on top of Mbed TLS, with TLS 1.3.

The source comes from the Wine and ReactOS Schannel, as adapted by win32ss:
  https://github.com/win32ss/reactos/tree/schannel_for_win/dll/win32/schannel
  (commit ecb8db8). It is covered by the GNU Lesser General Public License,
  version 2.1 or later, as stated at the top of each file.

Changes made for Kex8:
  - schannel_mbedtls.c: Windows primitives for the threading layer of Mbed TLS.
  - schannel_mbedtls.c: offer only ephemeral TLS 1.3 key exchange. The server
    then sends no session tickets (RFC 8446, 4.6.1). Two tickets in one record
    make Mbed TLS 4.2.0 fail with a bad MAC on the next record.
  - schannel_mbedtls.c: keep the size of the buffer when reading again after a
    session ticket.
  - schannel_mbedtls.c: report the negotiated protocol.
  - schannel_mbedtls.c: the trusted roots are read once from trusted-ca-list.pem
    in the directory above the DLL, not from a path in the registry. Without
    that file schannex refuses the credential, and KxSspi uses the system
    Schannel; a connection is never made without verification.
  - schannel_wine.c: ISC_REQ_MANUAL_CRED_VALIDATION and
    SCH_CRED_MANUAL_CRED_VALIDATION leave the validation to the program.
  - secur32_wine.c and others: only the code needed by KxSspi is built, and
    the Wine debug and list headers are replaced by the small ones in wine\.
    Errors go to the log of the program (%AppData%\Kex8\<program>.log).

Mbed TLS 4.2.0 is linked statically, from Import Libraries.
