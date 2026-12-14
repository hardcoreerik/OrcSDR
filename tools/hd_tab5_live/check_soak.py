"""Exercise the serial test driver with a controlled clock, without a device."""
import io
from unittest.mock import patch
import soak

class Radio:
    def __init__(self,delay):
        self.delay=delay
        self.now=0
        self.serial=self
        self.line=""
        self.volume=248
        self.on=False
        self.requested=1
        self.switch_at=0
        self.damage_reply=True
        self.actions=[]
        self.fail=False

    def send(self,cmd):
        self.actions.append((cmd,self.now))
        if cmd.startswith("RTL_VOLUME "):
            self.volume=int(cmd.split()[-1])
            self.line="RTL_VOLUME_OK"
        elif cmd.startswith("RTL_SOUND "):
            self.on=cmd.endswith(" ON")
            self.line="RTL_SOUND_OK"
        elif cmd=="RTL_UI STATUS":
            self.line=f"RTL_UI_STATUS screen=fm audio_enabled={int(self.on)} volume={self.volume} frequency_hz=91900000"
        elif cmd.startswith("RTL_FM HD "):
            if cmd.endswith(" 2") and self.requested==1:
                self.switch_at=self.now+4
            if cmd[-1] in "12":
                self.requested=int(cmd[-1])
                self.delay=0
            busy=self.on and self.now>=self.delay
            live=busy and self.now>=self.delay+3
            playing=1 if self.now<self.switch_at else self.requested
            self.line=(f"RTL_FM_HD state=FM / HD AUTO busy={int(busy)} live={int(live)} "
                       f"hd={playing} requested={self.requested} speaker_hd={playing if live else 0} hz=91900000 frames={int(self.now) if busy else 0} "
                       "gaps=0 erased=0 rejected=0 name=KRVM title=live=0 gaps=9")
            if cmd.endswith(" 2") and self.damage_reply:
                self.damage_reply=False
                self.line=self.line.split(" frames=")[0]+" frames=1ocks=450 ms=161345 gaps=0"
        else:
            self.line={"RTL_DRIVER STATUS":"RTL_DRIVER_STATUS state=STREAMING",
                       "RTL_SIGNAL":"RTL_SIGNAL_STATUS","RTL_HEALTH":"RTL_HEALTH_STATUS"}[cmd]

    def readline(self):
        self.now+=.05
        if self.fail and self.now>15:
            self.fail=False
            return b"HD_FAIL codec_late"
        line,self.line=self.line,""
        return line.encode()

for delay,manual,fail in ((4,False,False),(100,False,False),(100,True,False),(4,False,True)):
    radio=Radio(delay)
    radio.fail=fail
    log=io.StringIO()
    with patch.object(soak.time,"monotonic",lambda:radio.now):
        try:
            soak.run(radio,log,60,manual=manual)
        except RuntimeError as exc:
            if fail:
                assert "continuity" in str(exc),exc
            else:
                assert not manual and delay==100 and "automatic" in str(exc),exc
        else:
            assert "hd=1 requested=2 speaker_hd=1" in log.getvalue()
            assert log.getvalue().count("TEST_MALFORMED")==1
            assert sum(cmd=="RTL_FM HD 2" for cmd,_ in radio.actions)==1
            assert not fail and (delay==4 or manual) and "TEST_ACQUIRED" in log.getvalue()
    assert manual==any(c=="RTL_FM HD 1" for c,t in radio.actions)
    assert not radio.on and radio.volume==248
print("PASS delayed automatic acquisition, missing automatic start, manual start, metadata isolation, between-poll failure, restoration")
