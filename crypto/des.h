/* adapted from Brad Conte's des.h, public domain; see LICENSE. */
#ifndef WMADECRYPT_DES_H
#define WMADECRYPT_DES_H
#include "types.h"
#define DES_BLOCK_SIZE 8
typedef enum { DES_ENCRYPT, DES_DECRYPT } DES_MODE;
void des_key_setup(const BYTE key[], BYTE schedule[][6], DES_MODE mode);
void des_crypt(const BYTE in[], BYTE out[], const BYTE key[][6]);
#endif
