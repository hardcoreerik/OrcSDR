// Generate known-clear, offline P25 Phase II waveform from two external AMBE49 files.
// Build only beneath GopherTrunk bd43e0545023f5805bf4f2ec58224fbad873f0b0.
// No radio access, encoded speech, encryption, or dependencies bundled.
package main

import (
	"bufio"
	"crypto/sha256"
	"encoding/binary"
	"encoding/hex"
	"encoding/json"
	"fmt"
	"os"
	"path/filepath"

	"github.com/MattCheramie/GopherTrunk/internal/dsp/demod"
	"github.com/MattCheramie/GopherTrunk/internal/radio/framing"
	p "github.com/MattCheramie/GopherTrunk/internal/radio/p25/phase2"
)

const maxWords = 2500 // 50 seconds before the small protocol lead/tail.
type word struct {
	At, Physical, Logical, Index int
	AMBE49                       string
}
type event struct {
	At, Physical, Logical int
	MAC                   string
}
type manifest struct {
	WACN                               uint32
	System, NAC                        uint16
	Sources                            [2]uint32
	Groups                             [2]uint16
	Seed                               uint64
	Words                              []word
	Events                             []event
	InputWords, PaddingWords           [2]int
	ParameterSHA256                    [2]string
	SamplesPerSymbol, SymbolsPerSecond int
}

func check(err error) {
	if err != nil {
		panic(err)
	}
}
func params(path string) (out [][]byte, hash string) {
	f, e := os.Open(path)
	check(e)
	defer f.Close()
	br := bufio.NewScanner(f)
	h := sha256.New()
	for br.Scan() {
		t := br.Bytes()
		if len(t) != 49 {
			panic(fmt.Sprintf("%s:%d expected exactly 49 ASCII bits", path, len(out)+1))
		}
		packed := make([]byte, 7)
		for x, c := range t {
			if c != '0' && c != '1' {
				panic(fmt.Sprintf("%s:%d non-binary input", path, len(out)+1))
			}
			packed[x>>3] |= (c - '0') << uint(7-(x&7))
		}
		_, _ = h.Write(packed)
		out = append(out, packed)
		if len(out) > maxWords {
			panic(fmt.Sprintf("%s: exceeds %d voice frames", path, maxWords))
		}
	}
	check(br.Err())
	if len(out) == 0 {
		panic("empty parameter file: " + path)
	}
	return out, hex.EncodeToString(h.Sum(nil))
}

func run() {
	if len(os.Args) != 4 {
		panic("usage: orc-speech-fixture SLOT0.49 SLOT1.49 OUT")
	}
	var inputs [2][][]byte
	m := manifest{WACN: 0xBEE12, System: 0x345, NAC: 0x678, Sources: [2]uint32{0x123451, 0x123452}, Groups: [2]uint16{0x2411, 0x2422}, SamplesPerSymbol: 8, SymbolsPerSecond: 6000}
	for i := range inputs {
		inputs[i], m.ParameterSHA256[i] = params(os.Args[i+1])
		m.InputWords[i] = len(inputs[i])
		m.PaddingWords[i] = (18 - len(inputs[i])%18) % 18
		for j := 0; j < m.PaddingWords[i]; j++ {
			inputs[i] = append(inputs[i], inputs[i][len(inputs[i])-1])
		}
	}
	if m.ParameterSHA256[0] == m.ParameterSHA256[1] {
		panic("use distinct parameter streams for slot isolation")
	}
	var voiceSF [2]int
	for i := range inputs {
		voiceSF[i] = len(inputs[i]) / 18
	}
	m.Seed = framing.PN44SeedFromIdentity(m.WACN, m.System, m.NAC)
	masks := p.NewAirMasks(m.Seed)
	essData := make([]byte, 35)
	essData[19] = 0x80 >> 2
	ess, e := framing.EncodeRS63_35(essData)
	check(e)
	if len(ess) != 63 {
		panic("unexpected ESS codeword length")
	}
	var trace []byte
	var readAt [2]int
	var tracker [2]p.ESSTracker
	var essVerified [2]int
	// Two idle/acquisition superframes; then one with PTT, each slot's
	// complete voice cadence, each slot's own END_PTT, and two trailing idle SFs.
	const pttSF = 2
	const voiceStart = pttSF + 1
	for sf := 0; sf < voiceStart+max(voiceSF[0], voiceSF[1])+3; sf++ {
		for phys := 0; phys < p.AirSlotsPerSuperframe; phys++ {
			lg := p.AirSlotLogicalChannel(phys)
			duid := p.DUIDDATCHScrambled
			var mac []byte
			var voices [][]byte
			switch {
			case sf == pttSF && (phys == 8 || phys == 9):
				duid = p.DUIDFACCHClear
				mac = p.AirMACPTTBytes(p.MACPTT{Encryption: p.EncryptionSync{AlgorithmID: 0x80}, Source: m.Sources[lg], Group: m.Groups[lg]})
			case sf == voiceStart+voiceSF[lg] && phys < 2:
				duid = p.DUIDFACCHClear
				mac = make([]byte, 18)
				mac[0] = byte(p.AirMACEndPTT) << 5
				binary.BigEndian.PutUint16(mac[1:3], m.NAC)
				mac[13] = byte(m.Sources[lg] >> 16)
				binary.BigEndian.PutUint16(mac[14:16], uint16(m.Sources[lg]))
				binary.BigEndian.PutUint16(mac[16:18], m.Groups[lg])
			case phys >= 10:
				duid = p.DUIDSACCHScrambled
				mac = make([]byte, 21)
				mac[0] = 4 << 5 // Empty MAC_ACTIVE is a verified neutral SACCH.
			case sf >= voiceStart && sf < voiceStart+voiceSF[lg] && phys < 10:
				duid = p.DUIDVoice4
				if phys >= 8 {
					duid = p.DUIDVoice2
				}
				n := duid.VoiceFrames()
				voices = inputs[lg][readAt[lg] : readAt[lg]+n]
				readAt[lg] += n
			}
			at := len(trace)
			var pkt []byte
			if mac != nil {
				pkt, e = p.EncodeAirMACPacket(phys, duid, mac, masks, uint8(sf%4))
				check(e)
				if duid == p.DUIDFACCHClear {
					m.Events = append(m.Events, event{at, phys, lg, hex.EncodeToString(mac)})
				}
			} else {
				pkt, e = p.EncodeAirPacket(phys, duid, voices, masks, uint8(sf%4))
				check(e)
				if duid.IsVoice() {
					// Write the known-clear ESS over the upstream encoder's zero fill:
					// four data fragments in 4V, trailing RS parity in 2V.
					start := 19 + 4*(phys/2)
					n := 4
					if duid == p.DUIDVoice2 {
						start = 35
						n = 28
					}
					bodyOffset := 74
					for _, h := range ess[start : start+n] {
						for shift := 4; shift >= 0; shift -= 2 {
							if bodyOffset == 122 {
								bodyOffset++
							} // DUID, not ESS
							pkt[20+bodyOffset] ^= (h >> uint(shift)) & 3
							bodyOffset++
						}
					}
					for i, f := range voices {
						m.Words = append(m.Words, word{at, phys, lg, i, hex.EncodeToString(f)})
					}
				}
			}
			b := p.AirBurst{StartDibit: at, Slot: phys, LogicalChannel: lg, DUID: duid, Packet: pkt}
			if mac != nil {
				decoded, ok := p.DecodeAirMAC(b, masks)
				if !ok || hex.EncodeToString(decoded.Bytes) != hex.EncodeToString(mac) {
					panic("control verification failed")
				}
				if duid == p.DUIDSACCHScrambled {
					// Exact MAC bytes were verified above.
				} else if sf == pttSF {
					got, ok := decoded.PTT()
					if !ok || got.Encryption.AlgorithmID != 0x80 || got.Source != m.Sources[lg] || got.Group != m.Groups[lg] {
						panic("PTT verification failed")
					}
				} else {
					got, ok := decoded.EndPTT()
					if !ok || got.ColorCode != m.NAC || got.Source != m.Sources[lg] || got.Group != m.Groups[lg] {
						panic("END PTT verification failed")
					}
				}
			}
			if duid.IsVoice() {
				decoded, errs := p.ExtractAirVoiceFrames(b, masks)
				if errs != 0 || len(decoded) != len(voices) {
					panic("voice verification failed")
				}
				for i, f := range voices {
					if hex.EncodeToString(decoded[i]) != hex.EncodeToString(f) {
						panic("AMBE49 mismatch")
					}
				}
				es, corrected, ok := tracker[lg].Add(b, masks)
				if duid == p.DUIDVoice2 {
					if !ok || corrected != 0 || es.AlgorithmID != 0x80 || es.KeyID != 0 || es.MessageIndicator != [9]byte{} {
						panic("ESS verification failed")
					}
					essVerified[lg]++
				}
			}
			trace = append(trace, pkt...)
		}
	}
	out := os.Args[3]
	check(os.MkdirAll(out, 0700))
	save := func(name string, b []byte) { check(os.WriteFile(filepath.Join(out, name), b, 0600)) }
	save("lab.dibits", trace)
	info, e := json.MarshalIndent(m, "", "  ")
	check(e)
	save("expected.json", info)
	iq := demod.ModulateHDQPSKSpec(trace, 8, 8, 0.20)
	buf := make([]byte, 4*len(iq))
	for i, x := range iq {
		binary.LittleEndian.PutUint16(buf[i*4:], uint16(int16(real(x)*6000)))
		binary.LittleEndian.PutUint16(buf[i*4+2:], uint16(int16(imag(x)*6000)))
	}
	save("lab.cs16", buf)
	fmt.Printf("exact aligned voice words=%d (slot0 %d + %d pad, slot1 %d + %d pad), clear ESS=%v, verified FACCH events=%d, IQ samples=%d\n", len(m.Words), m.InputWords[0], m.PaddingWords[0], m.InputWords[1], m.PaddingWords[1], essVerified, len(m.Events), len(iq))
}

func main() { run() }
