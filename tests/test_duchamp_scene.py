import importlib.util
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / 'tools/duchamp_scene.py'
spec = importlib.util.spec_from_file_location('duchamp_scene', path)
scene = importlib.util.module_from_spec(spec)
spec.loader.exec_module(scene)


class Scene(unittest.TestCase):
    def test_library_is_recognized_in_both_languages(self):
        self.assertEqual(scene.classify(['Q Biblioteca de apps', 'Sugeridas']), 'app-library')
        self.assertEqual(scene.classify(['App Library', 'Suggestions']), 'app-library')

    def test_spotlight_does_not_count_as_app_library(self):
        self.assertEqual(scene.classify(['Sugerencias de Siri', 'Q Buscar Buscar', 'espacio']), 'spotlight')

    def test_second_home_needs_several_distinct_app_labels(self):
        self.assertEqual(scene.classify(['Books', 'Stocks', 'Watch', 'Freeform', 'Shortcuts', 'Find My']), 'home-second')
        self.assertEqual(scene.classify(['Home', 'Calendar', 'Title', '123']), 'unknown')

    def test_first_home_is_distinct_from_second(self):
        self.assertEqual(scene.classify(['FaceTime', 'Photos', 'Mail', 'Notes', 'Clock', 'Settings']), 'home-first')

    def test_repeated_single_label_and_blank_frame_are_not_a_scene(self):
        self.assertEqual(scene.classify(['Books']*12), 'unknown')
        self.assertEqual(scene.classify(['23:11', '75%']), 'unknown')
