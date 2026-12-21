/* Checks Halcyon's crypto against published test vectors. */
#include <stdio.h>
#include "../src/common/crypto.h"
static int fails;
static void hexs(const char *h, u8 *o, int n) { for (int i = 0; i < n; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = (u8)v; } }
extern int sscanf(const char *, const char *, ...);
static void check(const char *name, const u8 *got, const char *want_hex, int n) {
    u8 w[64]; hexs(want_hex, w, n); int ok = 1; for (int i = 0; i < n; i++) if (got[i] != w[i]) ok = 0;
    printf("%-34s %s\n", name, ok ? "PASS" : "FAIL"); if (!ok) { fails++; for (int i = 0; i < n; i++) printf("%02x", got[i]); printf("\n"); }
}
int main(void) {
    u8 o[64], k[64];
    sha1((const u8 *)"abc", 3, o); check("SHA-1 \"abc\" (FIPS 180)", o, "a9993e364706816aba3e25717850c26c9cd0d89d", 20);
    sha1((const u8 *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, o);
    check("SHA-1 448-bit message", o, "84983e441c3bd26ebaae4aa1f95129e5e54670f1", 20);
    for (int i = 0; i < 20; i++) k[i] = 0x0b;
    hmac_sha1(k, 20, (const u8 *)"Hi There", 8, o); check("HMAC-SHA1 RFC 2202 case 1", o, "b617318655057264e28bc0b6fb378c8ef146be00", 20);
    hmac_sha1((const u8 *)"Jefe", 4, (const u8 *)"what do ya want for nothing?", 28, o); check("HMAC-SHA1 RFC 2202 case 2", o, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79", 20);
    pbkdf2_sha1((const u8 *)"password", 8, (const u8 *)"salt", 4, 1, o, 20); check("PBKDF2 RFC 6070 c=1", o, "0c60c80f961f0e71f3a9b524af6012062fe037a6", 20);
    pbkdf2_sha1((const u8 *)"password", 8, (const u8 *)"salt", 4, 4096, o, 20); check("PBKDF2 RFC 6070 c=4096", o, "4b007901b765489abead49d926f721d065a429c1", 20);
    pbkdf2_sha1((const u8 *)"password", 8, (const u8 *)"IEEE", 4, 4096, o, 32);
    check("WPA PSK 802.11i H.4 (password/IEEE)", o, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e", 32);
    u8 key[16]; hexs("000102030405060708090a0b0c0d0e0f", key, 16);
    u8 pt[16]; hexs("00112233445566778899aabbccddeeff", pt, 16);
    Aes128 a; aes128_init(&a, key); aes128_encrypt(&a, pt, o); check("AES-128 FIPS 197 C.1 encrypt", o, "69c4e0d86a7b0430d8cdb78070b4c55a", 16);
    aes128_decrypt(&a, o, o); check("AES-128 FIPS 197 C.1 decrypt", o, "00112233445566778899aabbccddeeff", 16);
    u8 wr[24]; hexs("1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5", wr, 24);
    int ok = aes_key_unwrap(key, wr, 24, o); check("AES key unwrap RFC 3394 4.1", o, "00112233445566778899aabbccddeeff", 16);
    if (!ok) { printf("  (integrity check failed)\n"); fails++; }
    /* ---- TLS 1.2 primitives ---- */
    sha256((const u8 *)"abc", 3, o); check("SHA-256 \"abc\" (FIPS 180)", o, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32);
    sha256((const u8 *)"", 0, o); check("SHA-256 empty", o, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", 32);
    sha256((const u8 *)"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, o);
    check("SHA-256 448-bit message", o, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", 32);
    { const u8 *p[1] = { (const u8 *)"Hi There" }; u32 l[1] = { 8 }; hmac_sha256_v(k, 20, p, l, 1, o); }
    check("HMAC-SHA256 RFC 4231 case 1", o, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", 32);
    { const u8 *p[1] = { (const u8 *)"what do ya want for nothing?" }; u32 l[1] = { 28 }; hmac_sha256_v((const u8 *)"Jefe", 4, p, l, 1, o); }
    check("HMAC-SHA256 RFC 4231 case 2", o, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", 32);
    u8 sc[32], pt2[32], ap[32], bp[32], s1[32], s2[32];
    hexs("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", sc, 32);
    hexs("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", pt2, 32);
    x25519(o, sc, pt2); check("X25519 RFC 7748 5.2 vector 1", o, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", 32);
    u8 ak[32], bk[32];
    hexs("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", ak, 32);
    hexs("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bk, 32);
    x25519_base(ap, ak); check("X25519 6.1 Alice public key", ap, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", 32);
    x25519_base(bp, bk); check("X25519 6.1 Bob public key", bp, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", 32);
    x25519(s1, ak, bp); check("X25519 6.1 shared (Alice side)", s1, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", 32);
    x25519(s2, bk, ap); check("X25519 6.1 shared (Bob side)", s2, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", 32);
    u8 gk[16] = { 0 }, iv[12] = { 0 }, tag[16], z16[16] = { 0 }, c64[64], p64[64], aad[20];
    Aes128 g; aes128_init(&g, gk);
    aes_gcm_encrypt(&g, iv, 0, 0, 0, 0, o, tag); check("AES-GCM test case 1 (tag)", tag, "58e2fccefa7e3061367f1d57a4e7455a", 16);
    aes_gcm_encrypt(&g, iv, 0, 0, z16, 16, o, tag); check("AES-GCM test case 2 (ciphertext)", o, "0388dace60b6a392f328c2b971b2fe78", 16);
    check("AES-GCM test case 2 (tag)", tag, "ab6e47d42cec13bdf53a67b21257bddf", 16);
    hexs("feffe9928665731c6d6a8f9467308308", gk, 16); aes128_init(&g, gk); hexs("cafebabefacedbaddecaf888", iv, 12);
    hexs("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255", p64, 64);
    aes_gcm_encrypt(&g, iv, 0, 0, p64, 64, c64, tag);
    check("AES-GCM test case 3 (ciphertext)", c64, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091473f5985", 64);
    check("AES-GCM test case 3 (tag)", tag, "4d5c2af327cd64a62cf35abd2ba6fab4", 16);
    hexs("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad, 20);
    aes_gcm_encrypt(&g, iv, aad, 20, p64, 60, c64, tag);
    check("AES-GCM test case 4 (with AAD, tag)", tag, "5bc94fbc3221a5db94fae95ae7121a47", 16);
    u8 back[64]; int okd = aes_gcm_decrypt(&g, iv, aad, 20, c64, 60, back, tag);
    check("AES-GCM test case 4 decrypt", back, "d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", 60);
    tag[0] ^= 1; int bad = aes_gcm_decrypt(&g, iv, aad, 20, c64, 60, back, tag);
    printf("%-34s %s\n", "AES-GCM rejects a forged tag", okd && !bad ? "PASS" : "FAIL"); if (!(okd && !bad)) fails++;
    /* AES-256 (FIPS 197 C.3) and AES-256-GCM (GCM spec test cases 13, 14) */
    { Aes128 a; u8 key[32], in[16], out[16]; hexs("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key, 32); hexs("00112233445566778899aabbccddeeff", in, 16);
      aes256_init(&a, key); aes128_encrypt(&a, in, out); check("AES-256 FIPS 197 C.3", out, "8ea2b7ca516745bfeafc49904b496089", 16);
      aes128_decrypt(&a, out, out); check("AES-256 decrypt", out, "00112233445566778899aabbccddeeff", 16);
      u8 z[32] = { 0 }, zi[12] = { 0 }, zp[16] = { 0 }, c[16], t[16]; aes256_init(&a, z);
      aes_gcm_encrypt(&a, zi, 0, 0, zp, 0, c, t); check("AES-256-GCM test case 13 (tag)", t, "530f8afbc74536b9a963b4f1c4cb738b", 16);
      aes_gcm_encrypt(&a, zi, 0, 0, zp, 16, c, t); check("AES-256-GCM test case 14 (ct)", c, "cea7403d4d606b6e074ec5d3baf39d18", 16); check("AES-256-GCM test case 14 (tag)", t, "d0d1c8a799996bf0265b98b5d48ab919", 16); }
    /* ChaCha20, Poly1305, AEAD (RFC 8439 2.3.2, 2.5.2, 2.8.2) */
    { u8 key[32], n[12], blk[64]; hexs("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", key, 32); hexs("000000090000004a00000000", n, 12);
      chacha20_block(key, 1, n, blk); check("ChaCha20 block RFC 8439 2.3.2", blk, "10f1e7e4d13b5915500fdd1fa32071c4c7d1f4c733c068030422aa9ac3d46c4ed2826446079faa0914c2d705d98b02a2b5129cd1de164eb9cbd083e8a2503c4e", 64);
      u8 pk[32], tag[16]; hexs("85d6be7857556d337f4452fe42d506a80103808afb0db2fd4abff6af4149f51b", pk, 32);
      poly1305(pk, (const u8 *)"Cryptographic Forum Research Group", 34, tag); check("Poly1305 RFC 8439 2.5.2", tag, "a8061dc1305136c6c22b8baf0c0127a9", 16);
      const char *pt = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
      u8 k2[32], n2[12], ad[12], ct[114], t2[16], back[114]; hexs("808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f", k2, 32); hexs("070000004041424344454647", n2, 12); hexs("50515253c0c1c2c3c4c5c6c7", ad, 12);
      chacha_poly_encrypt(k2, n2, ad, 12, (const u8 *)pt, 114, ct, t2);
      check("ChaCha20-Poly1305 RFC 8439 2.8.2 (ct)", ct, "d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116", 64);
      check("ChaCha20-Poly1305 RFC 8439 2.8.2 (tag)", t2, "1ae10b594f09e26a7e902ecbd0600691", 16);
      int ok = chacha_poly_decrypt(k2, n2, ad, 12, ct, 114, back, t2); t2[3] ^= 1; int bad = chacha_poly_decrypt(k2, n2, ad, 12, ct, 114, back, t2);
      printf("%-34s %s\n", "ChaCha20-Poly1305 decrypt / forgery", ok && !bad && back[0] == 'L' ? "PASS" : "FAIL"); if (!(ok && !bad)) fails++; }
    /* HKDF (RFC 5869 case 1) and HMAC-SHA384 (RFC 4231 case 2) */
    { u8 ikm[22], salt[13], prk[32]; for (int i = 0; i < 22; i++) ikm[i] = 0x0b; for (int i = 0; i < 13; i++) salt[i] = (u8)i;
      hkdf_extract(32, salt, 13, ikm, 22, prk); check("HKDF-Extract RFC 5869 case 1", prk, "077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5", 32);
      const u8 *p[1] = { (const u8 *)"what do ya want for nothing?" }; u32 l[1] = { 28 }; u8 h[48];
      hmac_v(48, (const u8 *)"Jefe", 4, p, l, 1, h); check("HMAC-SHA384 RFC 4231 case 2", h, "af45d2e376484031617f78d2b58a6b1b9c7ef464f5a01b47e42ec3736322445e8e2240ca5e69e2c78b3239ecfab21649", 48);
      /* TLS 1.3 key schedule start (RFC 8448: early secret with no PSK) */
      u8 zero[32] = { 0 }, es[32]; hkdf_extract(32, 0, 0, zero, 32, es); check("TLS 1.3 early secret (RFC 8448)", es, "33ad0a1c607ec03b09e6cd9893680ce210adf300aa1f2660e1b22e10f170f92a", 32);
      u8 empty[32]; sha256((const u8 *)"", 0, empty); u8 der[32]; hkdf_expand_label(32, es, "derived", empty, 32, der, 32);
      check("TLS 1.3 derived secret (RFC 8448)", der, "6f2615a108c702c5678f54fc9dbab69716c076189c48250cebeac3576c3611ba", 32); }
    return fails ? 1 : 0;
}
