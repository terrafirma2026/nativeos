"""Boot menu transactions with temporary text payloads and simulated release metadata."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

with patch("ctypes.CDLL"):
    import install as installer


class Slots(unittest.TestCase):
    def test_publish_rollback(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            boot, payload = root/"boot", root/"media"
            config = boot/"limine"/"limine.conf"
            config.parent.mkdir(parents=True)
            payload.mkdir()
            record = bytes(72)
            windows = "/Windows Boot Manager\n"
            slots = {"base": (0, ("",""))}
            first = installer.menu(record, windows, slots, "base")
            (boot/"limine.conf").write_bytes(first)
            active = "base"
            for arch in installer.release.ARCHES:
                (payload/f"native-{arch}.elf").write_text(arch)
            (payload/"Update.sig").write_text("test metadata")
            with patch.multiple(installer, BOOT=boot, CONFIG=config, PAYLOAD=payload), patch("os.sync"):
                for number, expected in enumerate(("A","B","A","base"), 1):
                    update = number<=2
                    new = (number, ("#first","#second"))
                    with patch.object(installer,"incoming",new,create=True), patch.object(installer,"version",return_value=new):
                        active = installer.activate(record,(active,slots),update,windows)
                    self.assertEqual(active,expected)
                    self.assertEqual(config.read_bytes(),installer.menu(record,windows,slots,active))
                    self.assertEqual((boot/"limine.conf").read_bytes(),first)
                    if number==1:
                        published = config.read_bytes()
                        with patch.object(installer,"incoming",new,create=True), patch.object(installer,"version",side_effect=OSError):
                            with self.assertRaises(OSError):
                                installer.activate(record,(active,slots),True,windows)
                        self.assertEqual(config.read_bytes(),published)
                self.assertEqual(config.read_bytes(), first)
                usb = installer.menu(bytes(41)+b"\1"+bytes(30), "", slots, "base")
                self.assertNotIn(b"volume.bin",usb)
                self.assertNotIn(b"Console.key",usb)
                self.assertNotIn(b"Windows",usb)


class Mbr(unittest.TestCase):
    def test_preserve_and_recover(self):
        old = b"loader".ljust(440,b"\0") + bytes(range(72)) + bytes(62*512)
        staged = b"L"*len(old)
        with tempfile.TemporaryDirectory() as tmp:
            disk = Path(tmp)/"sample"
            disk.write_bytes(old)
            with disk.open("r+b",buffering=0) as f:
                f.seek(446)
                f.write(b"new partition")
                table = disk.read_bytes()[440:512]
                write = installer.os.pwrite
                def short(fd, data, offset):
                    if not offset and data.startswith(b"L"):
                        return write(fd, data[:32], offset)
                    return write(fd, data, offset)
                with patch.object(installer.os, "pwrite", short):
                    with self.assertRaises(installer.Refused):
                        installer.mbr_publish(f,(old,staged))
                self.assertEqual(disk.read_bytes(),old[:440]+table+old[512:])
                installer.mbr_publish(f,(old,staged))
                self.assertEqual(disk.read_bytes(),staged[:440]+table+staged[512:])
                with self.assertRaises(installer.Refused):
                    installer.mbr_publish(f,(old,staged))
                with self.assertRaises(installer.Refused):
                    installer.mbr_plan({"path":disk},Path(tmp))
