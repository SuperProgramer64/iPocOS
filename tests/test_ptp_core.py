"""The phone's PTP camera as a computer drives it (Photos, Image Capture, Windows Explorer, gphoto2): device info,
session, storage, the DCIM tree, object info, a whole picture and a part of one; each phase one USB transfer."""
from pathlib import Path
import subprocess
import tempfile
import unittest

CORE = Path(__file__).resolve().parents[1] / 'ios16' / 'userland' / 'ptp'

HARNESS = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ptp_core.h"

static uint8_t picture[100000];
static uint8_t out[400000]; static size_t out_len;
static size_t ends[64]; static int nends;
static int scans;

static int scan(void *ctx, struct ptp_object *o, int max) {
  (void)ctx; (void)max; scans++;
  memset(o, 0, 3 * sizeof(*o));
  o[0] = (struct ptp_object){1, 0, PTP_FORMAT_ASSOCIATION, 0, "DCIM", "20261110T220000"};
  o[1] = (struct ptp_object){2, 1, PTP_FORMAT_ASSOCIATION, 0, "100APPLE", "20261110T220000"};
  o[2] = (struct ptp_object){3, 2, PTP_FORMAT_JPEG, sizeof(picture), "IMG_0001.JPG", "20261110T221500"};
  return 3;
}
static long rd(void *ctx, const struct ptp_object *ob, uint64_t off, uint8_t *b, size_t n) {
  (void)ctx; assert(ob->handle == 3);
  if (off >= sizeof(picture)) return 0;
  if (n > sizeof(picture) - off) n = sizeof(picture) - off;
  memcpy(b, picture + off, n); return (long)n;
}
static void put(void *ctx, const uint8_t *b, size_t n) { (void)ctx; assert(out_len + n <= sizeof(out)); memcpy(out + out_len, b, n); out_len += n; }
static void end(void *ctx) { (void)ctx; ends[nends++] = out_len; }
static const struct ptp_ops ops = {scan, rd, put, end};

static struct ptp p;
static uint32_t tx = 0;
static void cmd(uint16_t code, int n, uint32_t a, uint32_t b, uint32_t c) {
  uint8_t m[24]; uint32_t len = 12 + 4 * n;
  ptp_header(m, len, PTP_COMMAND, code, ++tx);
  uint32_t v[3] = {a, b, c};
  for (int i = 0; i < n; i++) ptp_wr32(m + 12 + 4 * i, v[i]);
  out_len = 0; nends = 0;
  ptp_input(&p, m, 5); ptp_input(&p, m + 5, len - 5);     /* split across reads */
}
/* the last transfer: a response; its code */
static uint16_t response(void) {
  size_t start = nends > 1 ? ends[nends - 2] : 0;
  assert(ptp_rd16(out + start + 4) == PTP_RESPONSE && ptp_rd32(out + start + 8) == tx);
  return ptp_rd16(out + start + 6);
}

int main(void) {
  for (size_t i = 0; i < sizeof(picture); i++) picture[i] = (uint8_t)(i * 7 + 3);
  ptp_init(&p, &ops, NULL);
  p.capacity = 137438949376ull; p.free_bytes = 130796150784ull; p.serial = "4dcae27e";

  /* before a session: device info answers, the rest does not */
  cmd(PTP_GET_DEVICE_INFO, 0, 0, 0, 0);
  assert(nends == 2 && ptp_rd16(out + 4) == PTP_DATA && ptp_rd32(out) == ends[0] && response() == PTP_OK);
  assert(ptp_rd16(out + 12) == 100);
  cmd(PTP_GET_STORAGE_IDS, 0, 0, 0, 0); assert(nends == 1 && response() == PTP_SESSION_NOT_OPEN);

  cmd(PTP_OPEN_SESSION, 1, 1, 0, 0); assert(nends == 1 && response() == PTP_OK && scans == 1);
  /* a computer that comes back (unplugged, reset) opens again: the new session replaces the old */
  cmd(PTP_OPEN_SESSION, 1, 2, 0, 0); assert(response() == PTP_OK && p.session == 2 && scans == 2);

  cmd(PTP_GET_STORAGE_IDS, 0, 0, 0, 0);
  assert(nends == 2 && ptp_rd32(out + 12) == 1 && ptp_rd32(out + 16) == PTP_STORAGE && response() == PTP_OK);
  cmd(PTP_GET_STORAGE_INFO, 1, PTP_STORAGE, 0, 0);
  assert(nends == 2 && ptp_rd16(out + 12) == 3 && ptp_rd16(out + 16) == 1 && response() == PTP_OK);
  uint64_t cap = ptp_rd32(out + 18) | (uint64_t)ptp_rd32(out + 22) << 32; assert(cap == 137438949376ull);
  cmd(PTP_GET_STORAGE_INFO, 1, 5, 0, 0); assert(response() == PTP_INVALID_STORAGE_ID);

  /* the tree: the root has DCIM, DCIM has 100APPLE, all has 3, JPEGs 1 */
  cmd(PTP_GET_OBJECT_HANDLES, 3, PTP_STORAGE, 0, 0xffffffffu);
  assert(nends == 2 && ptp_rd32(out + 12) == 1 && ptp_rd32(out + 16) == 1 && response() == PTP_OK);
  cmd(PTP_GET_OBJECT_HANDLES, 3, PTP_STORAGE, 0, 1); assert(ptp_rd32(out + 12) == 1 && ptp_rd32(out + 16) == 2);
  cmd(PTP_GET_OBJECT_HANDLES, 3, 0xffffffffu, 0, 0); assert(ptp_rd32(out + 12) == 3);
  cmd(PTP_GET_NUM_OBJECTS, 3, PTP_STORAGE, PTP_FORMAT_JPEG, 0);
  assert(nends == 1 && response() == PTP_OK && ptp_rd32(out + 12) == 1);
  cmd(PTP_GET_OBJECT_HANDLES, 3, PTP_STORAGE, 0, 77); assert(response() == PTP_INVALID_PARENT);

  /* object info: the picture's name, size, parent */
  cmd(PTP_GET_OBJECT_INFO, 1, 3, 0, 0);
  assert(nends == 2 && ptp_rd32(out + 12) == PTP_STORAGE && ptp_rd16(out + 16) == PTP_FORMAT_JPEG);
  assert(ptp_rd32(out + 20) == sizeof(picture) && ptp_rd32(out + 12 + 38) == 2);
  const uint8_t *name = out + 12 + 52;
  assert(name[0] == 13 && name[1] == 'I' && name[3] == 'M' && name[2 * 12 - 1] == 'G');
  cmd(PTP_GET_OBJECT_INFO, 1, 2, 0, 0); assert(ptp_rd16(out + 16) == PTP_FORMAT_ASSOCIATION && ptp_rd16(out + 12 + 42) == 1);
  cmd(PTP_GET_OBJECT_INFO, 1, 99, 0, 0); assert(response() == PTP_INVALID_OBJECT_HANDLE);

  /* the whole picture: one data transfer of 12 + size bytes, then the response */
  cmd(PTP_GET_OBJECT, 1, 3, 0, 0);
  assert(nends == 2 && ends[0] == 12 + sizeof(picture) && ptp_rd32(out) == 12 + sizeof(picture));
  assert(!memcmp(out + 12, picture, sizeof(picture)) && response() == PTP_OK);
  /* a part */
  cmd(PTP_GET_PARTIAL_OBJECT, 3, 3, 99990, 1000);
  assert(nends == 2 && ends[0] == 12 + 10 && !memcmp(out + 12, picture + 99990, 10));
  assert(response() == PTP_OK && ptp_rd32(out + ends[0] + 12) == 10);
  cmd(PTP_GET_OBJECT, 1, 2, 0, 0); assert(response() == PTP_INVALID_OBJECT_HANDLE);
  cmd(PTP_GET_THUMB, 1, 3, 0, 0); assert(response() == PTP_NO_THUMBNAIL);
  cmd(0x9801, 1, 3, 0, 0); assert(response() == PTP_OPERATION_NOT_SUPPORTED);

  cmd(PTP_CLOSE_SESSION, 0, 0, 0, 0); assert(response() == PTP_OK);
  cmd(PTP_GET_OBJECT, 1, 3, 0, 0); assert(response() == PTP_SESSION_NOT_OPEN);
  puts("ok");
  return 0;
}
'''


class Ptp(unittest.TestCase):
    def test_a_computer_imports_a_picture(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / 'ptp.c'
            source.write_text(HARNESS)
            binary = Path(tmp) / 'ptp'
            result = subprocess.run(['clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                                     '-fsanitize=address,undefined', '-I', str(CORE), str(source),
                                     '-o', str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = subprocess.run([str(binary)], capture_output=True, text=True)
            self.assertEqual(result.returncode, 0, result.stderr + result.stdout)


if __name__ == '__main__':
    unittest.main()
