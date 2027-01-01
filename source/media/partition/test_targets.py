"""Simulate installed controller routes without opening any host device."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch
import resize as r


class Targets(TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        paths = patch.object(r, "Path", side_effect=lambda name, *parts:
            self.root.joinpath(name[1:], *parts) if name.startswith("/sys/") else Path(name, *parts))
        paths.start()
        self.addCleanup(paths.stop)
        self.disk = {"transport":"nvme", "size":256*r.MIB, "sector":512,
                     "maj:min":"259:0", "path":"/dev/nvme0n1"}

    def test_emmc(self):
        disk = dict(self.disk,transport="emmc",path="/dev/mmcblk0",size=4096*r.MIB)
        path = self.root/"sys/dev/block"
        path.mkdir(parents=True)
        for address in ("fe2c0000.mmc","fe2e0000.mmc"):
            host = self.root/address
            host.mkdir()
            (host/"driver").symlink_to(self.root/"sdhci-dwcmshc")
            (path/"259:0").symlink_to(host/"mmc_host/mmc0/mmc0:0001/block/mmcblk0")
            self.assertEqual(r.arm_target(disk,"OPI5PLUS"),address=="fe2e0000.mmc")
            self.assertFalse(r.arm_target(disk,"PI4"))
            self.assertFalse(r.arm_target(dict(disk,size=2048*r.MIB),"OPI5PLUS"))
            self.assertFalse(r.arm_target(dict(disk,sector=4096),"OPI5PLUS"))
            (host/"driver").unlink()
            self.assertFalse(r.arm_target(disk,"OPI5PLUS"))
            (path/"259:0").unlink()
        for suffix in ("boot0","boot1","rpmb","p1"):
            with self.assertRaises(r.Refused):
                r.disk_path("/dev/mmcblk0"+suffix,sd=True)

    def test_sd(self):
        disk = dict(self.disk,transport="sd",path="/dev/mmcblk0",size=4096*r.MIB)
        path = self.root/"sys/dev/block"
        path.mkdir(parents=True)
        for address in ("fe2c0000.mmc","fe2e0000.mmc"):
            host = self.root/address
            block = host/"mmc_host/mmc0/mmc0:0001/block/mmcblk0"
            (block/"device").mkdir(parents=True)
            (path/"259:0").symlink_to(block)
            (host/"driver").symlink_to(self.root/"dwmmc_rockchip")
            csd = block/"device/csd"
            for value in ("0"*32, "4"*31, "8"*32, "4"+"g"*31):
                csd.write_text(value)
                self.assertFalse(r.arm_target(disk,"OPI5PLUS"))
            csd.write_text("4"+"a"*31)
            self.assertEqual(r.arm_target(disk,"OPI5PLUS"),address=="fe2c0000.mmc")
            self.assertFalse(r.arm_target(dict(disk,size=2048*r.MIB),"OPI5PLUS"))
            self.assertFalse(r.arm_target(dict(disk,sector=4096),"OPI5PLUS"))
            (host/"driver").unlink()
            self.assertFalse(r.arm_target(disk,"OPI5PLUS"))
            (path/"259:0").unlink()

    def test_m2(self):
        pci = self.root/"fe150000.pcie/pci0000:00/0000:00:00.0/0000:01:00.0"
        pci.mkdir(parents=True)
        (pci/"class").write_text("0x010802")
        header = bytearray(64)
        header[61] = 1
        (pci/"config").write_bytes(header)
        dev = self.root/"sys/class/nvme/nvme0"
        dev.mkdir(parents=True)
        (dev/"device").symlink_to(pci)
        disk = self.root/"sys/block/nvme0n1"
        disk.mkdir(parents=True)
        (disk/"nsid").write_text("1")
        self.assertTrue(r.arm_target(self.disk,"OPI5PLUS"))
        self.assertFalse(r.arm_target(self.disk,"PI4"))
        self.assertFalse(r.arm_target(dict(self.disk,sector=4096),"OPI5PLUS"))
        (disk/"nsid").write_text("2")
        self.assertFalse(r.arm_target(self.disk,"OPI5PLUS"))
        (disk/"nsid").write_text("1")
        (pci/"config").write_bytes(bytes(64))
        self.assertFalse(r.arm_target(self.disk,"OPI5PLUS"))
        (pci/"class").write_text("0x010601")
        with self.assertRaises(r.Refused):
            r.pci_controller(self.disk)

    def test_removable(self):
        self.disk["transport"] = "sd"
        self.assertTrue(r.arm_target(self.disk,"PI4"))
        self.assertFalse(r.arm_target(self.disk,"OPI5PLUS"))
        self.disk["transport"] = "usb"
        host = self.root/"host"
        host.mkdir()
        path = self.root/"sys/dev/block"
        path.mkdir(parents=True)
        (path/"259:0").symlink_to(host/"disk")
        for driver in ("ehci-platform","xhci-hcd","xhci-pci"):
            (host/"driver").symlink_to(self.root/driver)
            for board in ("PI4","OPI5PLUS"):
                self.assertEqual(r.arm_target(self.disk,board),driver.startswith("xhci"))
            (host/"driver").unlink()
