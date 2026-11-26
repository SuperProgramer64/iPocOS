"""The phone's TOPRGU watchdog, with no hardware: what the loader writes to arm it, and how the kernel keeps it fed."""
from pathlib import Path
import subprocess
import tempfile
import unittest

CORE = Path(__file__).resolve().parents[1] / 'duchamp-kernel'
KERNEL = Path('/path/to/hakios-build-tools/drivers/input')


def run(body):
    with tempfile.TemporaryDirectory() as tmp:
        c = Path(tmp) / 't.c'
        c.write_text('#include <stdint.h>\n#include <stdio.h>\n#include "mtk_wdt_core.h"\nint main(void) { ' + body + ' return 0; }\n')
        binary = Path(tmp) / 't'
        subprocess.run(['clang', '-std=c11', '-fsanitize=address,undefined', '-I', str(CORE), str(c), '-o', str(binary)], check=True, capture_output=True)
        return subprocess.run([str(binary)], check=True, capture_output=True).stdout.decode()


class Length(unittest.TestCase):
    """Linux's mtk_wdt.c: a unit of the length is 512 ticks of 32 kHz, the field starts at bit 5, the key is 8."""

    def test_thirty_seconds(self):
        self.assertEqual(run('printf("%x", mtk_wdt_length(30));'), f'{(30 << 6) << 5 | 8:x}')

    def test_never_beyond_what_the_field_holds(self):
        self.assertEqual(run('printf("%x", mtk_wdt_length(100));'), run('printf("%x", mtk_wdt_length(31));'))

    def test_never_shorter_than_two_seconds(self):
        self.assertEqual(run('printf("%x", mtk_wdt_length(0));'), run('printf("%x", mtk_wdt_length(2));'))


class Mode(unittest.TestCase):
    def test_arming_resets_without_an_interrupt_first(self):
        out = int(run('printf("%u", mtk_wdt_mode_on(0x48u));'))
        self.assertEqual(out & 1, 1)                  # enabled
        self.assertEqual(out & (1 << 3), 0)           # no interrupt instead of a reset
        self.assertEqual(out & (1 << 6), 0)           # no dual mode
        self.assertEqual(out >> 24, 0x22)             # the key

    def test_disarming_keeps_the_rest(self):
        out = int(run('printf("%u", mtk_wdt_mode_off(0x105u));'))
        self.assertEqual(out & 1, 0)
        self.assertEqual(out & 0xffffff, 0x104)
        self.assertEqual(out >> 24, 0x22)


class RunMark(unittest.TestCase):
    """A word in RAM says an XNU run is under way: found still set at the next boot, that run never came back."""

    def mark(self, body):
        with tempfile.TemporaryDirectory() as tmp:
            c = Path(tmp) / 't.c'
            c.write_text('#include <stdint.h>\n#include <stdio.h>\n#include "boot_choice.h"\nint main(void) { ' + body + ' return 0; }\n')
            binary = Path(tmp) / 't'
            subprocess.run(['clang', '-std=c11', '-I', str(Path(__file__).resolve().parents[1] / 'duchamp-loader'), str(c), '-o', str(binary)], check=True, capture_output=True)
            return subprocess.run([str(binary)], check=True, capture_output=True).stdout.decode()

    def test_a_run_under_way_is_recognised(self):
        self.assertEqual(self.mark('printf("%d", run_never_came_back(RUN_MARK_RUNNING));'), '1')

    def test_anything_else_is_not(self):
        self.assertEqual(self.mark('printf("%d %d %d", run_never_came_back(0), run_never_came_back(0xffffffffffffffffull), run_never_came_back(RUN_MARK_RUNNING ^ 1));'), '0 0 0')

    def test_the_loader_sets_it_before_xnu_and_clears_it_on_return(self):
        source = (Path(__file__).resolve().parents[1] / 'duchamp-loader/duchamp_xnu.c').read_text()
        jump = source.split('jump_to_xnu(entry_pa, ba_pa);', 1)[0]
        self.assertIn('run_mark_set(RUN_MARK_RUNNING)', jump[-1500:])
        back = source.split('void xnu_checkpoint_return(', 1)[1].split('\n}\n', 1)[0]
        self.assertIn('run_mark_set(0)', back)

    def test_without_the_watchdog_the_loader_leaves_it_alone(self):
        """Measured 2026-11-07: the RAM does not survive a reset, so the mark only belongs to the watchdog experiment."""
        source = (Path(__file__).resolve().parents[1] / 'duchamp-loader/duchamp_xnu.c').read_text()
        blocks = ''.join(b.split('#endif', 1)[0] for b in source.split('#ifdef XNU_HW_WATCHDOG')[1:])
        self.assertIn('run_mark_set(RUN_MARK_RUNNING)', blocks)
        self.assertIn('run_never_came_back(', blocks)

    def test_a_run_that_never_came_back_goes_to_recovery(self):
        source = (Path(__file__).resolve().parents[1] / 'duchamp-loader/duchamp_xnu.c').read_text()
        main = source.split('void duchamp_main(uint64_t dtb)', 1)[1]
        self.assertLess(main.index('run_never_came_back('), main.index('chain_android(dtb, chain)'))


class Wiring(unittest.TestCase):
    LOADER = Path(__file__).resolve().parents[1] / 'duchamp-loader/duchamp_xnu.c'

    def test_the_loader_arms_it_only_when_asked_and_after_the_recovery_mark(self):
        source = self.LOADER.read_text()
        self.assertIn('#ifdef XNU_HW_WATCHDOG', source)
        blocks = [b.split('#endif', 1)[0] for b in source.split('#ifdef XNU_HW_WATCHDOG')[1:]]
        block = next(b for b in blocks if 'wdt_arm(XNU_HW_WATCHDOG)' in b)
        self.assertLess(block.index('reboot_mode_recovery'), block.index('wdt_arm(XNU_HW_WATCHDOG)'))

    def test_a_return_to_the_loader_disarms_it_first(self):
        source = self.LOADER.read_text()
        body = source.split('void xnu_checkpoint_return(', 1)[1]
        self.assertLess(body.index('wdt_disable()'), body.index('show_kernel_log'))

    def test_the_kernel_feeds_it(self):
        source = (KERNEL / 'hakios.mtkwdt.c').read_text()
        self.assertIn('MTK_WDT_RESTART_KEY', source)
        self.assertIn('"mtk_wdt"', source)


if __name__ == '__main__':
    unittest.main()
