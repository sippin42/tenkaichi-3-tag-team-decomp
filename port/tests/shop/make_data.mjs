// Shop client tests (parts T1 / T2): makes the fixed data of test_shop.c with node's crypto (OpenSSL) and the BACKEND'S
// OWN file encryption (bto-back/src/tagteam/assets/tt-asset-crypto.ts, imported read-only as it is).
//   node --experimental-strip-types port/tests/shop/make_data.mjs <path of tt-asset-crypto.ts>
// Writes next to this file:
//   vectors.txt  200 AES-256-GCM cases: "i aadLen plainLen sha256(ciphertext) tag". The inputs are not stored: key, iv,
//                AAD and plaintext are made from SHA-256 of "v<i>:key:<n>"..., which test_shop.c makes the same way.
//   blobs.json   4 files as the backend delivers them (DeliveredFile, TAGTEAM_API.md section 8): plaintext made the same
//                way ("blob:<name>:<n>", the recon's sizes: 843 776 = the largest skin, 870 400, 99 456, 1), encrypted
//                by encryptAsset (a random key and iv), the key wrapped with a synthetic KEK and unwrapped again (what
//                B4 / B7 do). Test data only: the keys protect nothing. test_shop.c checks that its own encryption of the
//                same plaintext with that key and iv hashes to the backend's sha256Cipher (the same bytes), then opens it.
import { writeFileSync } from 'node:fs';
import { createCipheriv, createHash, randomBytes } from 'node:crypto';
import { dirname, join } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url));
const mod = process.argv[2];
if (!mod) throw new Error('usage: make_data.mjs <tt-asset-crypto.ts>');
const { encryptAsset, decryptAsset, wrapKey, unwrapKey, sha256Hex } = await import(pathToFileURL(mod).href);

const gen = (tag, n) => {
  const parts = [];
  for (let c = 0, got = 0; got < n; c++, got += 32) parts.push(createHash('sha256').update(`${tag}:${c}`).digest());
  return Buffer.concat(parts).subarray(0, n);
};

const vec = [];
for (let i = 0; i < 200; i++) {
  const aadLen = i % 3 === 0 ? 0 : (i * 7) % 70;
  const plainLen = i < 100 ? i : (i * 131) % 5000;
  const key = gen(`v${i}:key`, 32), iv = gen(`v${i}:iv`, 12), aad = gen(`v${i}:aad`, aadLen), plain = gen(`v${i}:plain`, plainLen);
  const c = createCipheriv('aes-256-gcm', key, iv);
  if (aadLen) c.setAAD(aad);
  const body = Buffer.concat([c.update(plain), c.final()]);
  vec.push([i, aadLen, plainLen, createHash('sha256').update(body).digest('hex'), c.getAuthTag().toString('hex')].join(' '));
}
writeFileSync(join(here, 'vectors.txt'), vec.join('\n') + '\n');

const kek = randomBytes(32); // synthetic, only in this process
const files = [];
for (const [name, size] of [['skin_max', 843776], ['skin_850k', 870400], ['acc_max', 99456], ['tiny', 1]]) {
  const plain = gen(`blob:${name}`, size);
  const sha = sha256Hex(plain);
  const enc = encryptAsset(plain);
  const key = unwrapKey(wrapKey(enc.key, kek, sha), kek, sha);
  if (!key.equals(enc.key) || !decryptAsset(enc.cipher, key, enc.iv).equals(plain)) throw new Error('backend roundtrip');
  const sc = sha256Hex(enc.cipher);
  files.push({ name, file: { role: 'main', sha256: sha, size, sha256Cipher: sc, sizeCipher: enc.cipher.length,
    alg: 'AES-256-GCM', iv: enc.iv.toString('base64'), key: key.toString('base64'), url: `/tagteam/files/c/${sc}?exp=1&sig=x` } });
}
writeFileSync(join(here, 'blobs.json'), JSON.stringify({ files }, null, 1) + '\n');
console.log(`vectors.txt: ${vec.length}; blobs.json: ${files.map((f) => f.name + ' ' + f.file.size).join(', ')}`);
