"""Linux host checks without a physical PCI device."""
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from unittest.mock import Mock, patch

import wifi_check
from supervisor import radio


class SupervisorTest(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)

    def test_radio(self):
        p = self.root/"0000:05:00.0"
        p.mkdir()
        for name,value in {"class":"0x028000","device":"0x1234","vendor":"0xabcd"}.items():
            (p/name).write_text(value)
        self.assertIn("blocked",radio(p))
        group = self.root/"groups"/"7"
        members = group/"devices"
        members.mkdir(parents=True)
        (p/"iommu_group").symlink_to(group)
        (members/p.name).symlink_to(p)
        (p/"reset_method").write_text("bus flr")
        self.assertIn("blocked",radio(p))
        (p/"reset_method").write_text("flr bus")
        self.assertIn("blocked",radio(p))
        driver = self.root/"vfio-pci"
        driver.mkdir()
        (p/"driver").symlink_to(driver)
        (self.root/"7").symlink_to("/dev/null")
        self.assertEqual(radio(p,self.root)["group"],"7")
        (members/"0000:05:00.1").touch()
        self.assertIn("blocked",radio(p,self.root))
        (p/"class").write_text("0x010802")
        with self.assertRaises(ValueError):
            radio(p,self.root)

    def test_digest_and_fresh_output(self):
        image = self.root/"sample.iso"
        image.write_bytes(b"fixture")
        out = self.root/"run"
        command = [sys.executable,str(Path(__file__).with_name("supervisor.py"))]
        args = command+["test",str(image),"--sha256","0"*64,"--out",str(out)]
        result = subprocess.run(args,capture_output=True)
        self.assertEqual(result.returncode,1)
        status = json.loads(subprocess.check_output(command+["status",str(out)]))
        self.assertEqual(status["error"],"ISO digest mismatch")
        self.assertEqual(list(out.iterdir()),[out/"status.json"])
        self.assertNotEqual(subprocess.run(args,capture_output=True).returncode,0)
        self.assertEqual(image.read_bytes(),b"fixture")


class WifiTest(unittest.TestCase):
    def test_private_input(self):
        name, keys = wifi_check.profile(io.BytesIO(b"Lab 5G\nTest123!\n"))
        self.assertEqual(name,"Lab 5G")
        self.assertEqual(keys,["shift-t","e","s","t","1","2","3","shift-1"])
        for raw in (b"Lab\nabc\n",b"Lab\n12345678",b"Lab\n1234567\x1b\n",b" Lab\nTest123!\n"):
            with self.assertRaises(ValueError):
                wifi_check.profile(io.BytesIO(raw))

    def test_exact_network_name(self):
        metrics,ink = wifi_check.font()
        screen = bytearray(1280*800*3)
        pen = 0
        for c in "Test.":
            at,left,top,w,h,advance = metrics[ord(c)-32]
            for i in range(w*h):
                x = 264 + (pen+32)//64 + left + i%w
                y = 209 + top + i//w
                pos = (y*1280+x)*3
                screen[pos] = max(screen[pos],18+221*ink[at+i]//255)
            pen += advance
        self.assertTrue(wifi_check.matches(screen,"Test."))
        self.assertFalse(wifi_check.matches(screen,"Test"))
        self.assertFalse(wifi_check.matches(screen,"test."))

    def observe(self, frames, times=None):
        events = []
        guest = Mock()
        times = times or range(1,len(frames)+1)
        with patch.object(wifi_check,"join") as join, patch.object(wifi_check,"capture",side_effect=frames), \
             patch.object(wifi_check,"matches",side_effect=lambda image,label,**kw:image==label), \
             patch.object(wifi_check.time,"sleep"), patch.object(wifi_check.time,"monotonic",
                     side_effect=[0]+[t for i in times for t in (i-1,i)]+[times[-1]]):
            result = wifi_check.observe(guest,events.append,("Lab",[]),times[-1])
        join.assert_called_once()
        guest.key.assert_not_called()
        return events,result

    def test_passive_recovery(self):
        down = "QuZ waiting for network"
        up = "WPA2 connected"
        events,result = self.observe([down]*46+[up])
        self.assertEqual(events,["connected","recovered"])
        self.assertEqual(result,("recovered",45,1))
        self.assertEqual(self.observe([up]*60)[1],("no-qualifying-loss",0,60))
        self.assertEqual(self.observe([down]*46)[1][0],"recovery-unconfirmed")
        for gap in (up,"unknown"):
            events,result = self.observe([down]*30+[gap]+[down]*30+[up])
            self.assertEqual(events,["connected"])
            self.assertEqual(result[0],"no-qualifying-loss")

    def test_recovery_through_dhcp(self):
        down,up = "QuZ waiting for network","WPA2 connected"
        joining = ["WPA2 associated","Wi-Fi / DHCP discover","Wi-Fi / DHCP request"]
        for transition in (joining,joining[1:],joining[2:],joining+[down]+joining):
            events,result = self.observe([down]*46+transition+[up])
            self.assertEqual((events,result),(["connected","recovered"],("recovered",45,1)))
        for frames in ([down]*45+joining+[up], joining*16+[up],
                       [down]*46+joining+["unknown",up], [down]*46+joining):
            self.assertEqual(self.observe(frames)[0],["connected"])
        frames = [down]*46+joining+[up]
        self.assertEqual(self.observe(frames,[*range(1,48),50,51,52])[0],["connected"])

    def test_disconnect_required(self):
        events = []
        with patch.object(wifi_check,"join") as join, patch.object(wifi_check,"wait") as wait:
            wait.side_effect = RuntimeError("Still connected")
            with self.assertRaises(RuntimeError):
                wifi_check.reconnect(Mock(),events.append,("Lab",[]))
            self.assertEqual(events,["connected"])
            self.assertEqual(join.call_count,1)
            wait.side_effect = None
            events.clear()
            wifi_check.reconnect(Mock(),events.append,("Lab",[]))
            self.assertEqual(events,["connected","disconnected","reconnected"])


if __name__=="__main__":
    unittest.main()
