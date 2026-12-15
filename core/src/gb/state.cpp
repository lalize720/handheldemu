// Save states for the Game Boy / Color core.
#include "gb.h"

namespace emu::gb {

namespace {
constexpr uint32_t kMagic = 0x53424748;  // "HGBS"
// Version 2 added APU hardware-quirk state; version 1 states still load.
constexpr uint32_t kVersion = 2;
constexpr uint32_t kOldestVersion = 1;
}  // namespace

void Cartridge::serialize(StateIO& s) {
    s.ioFixed(ram_);
    s.io(ramEnabled_);
    s.io(romBank_);
    s.io(ramBank_);
    s.io(bankHi_);
    s.io(mbc1Mode_);
    s.io(rtc_);
    s.io(rtcLatched_);
    s.io(rtcLatchPrev_);
    s.io(rtcSubCycles_);
}

void Cpu::serialize(StateIO& s) {
    s.io(a); s.io(f); s.io(b); s.io(c); s.io(d); s.io(e); s.io(h); s.io(l);
    s.io(sp); s.io(pc);
    s.io(ime); s.io(halted); s.io(stopped);
    s.io(eiDelay_);
    s.io(haltBug_);
}

void Ppu::serialize(StateIO& s) {
    s.io(vram_); s.io(oam_); s.io(bgPal_); s.io(objPal_);
    s.io(bcps_); s.io(ocps_);
    s.io(lcdc_); s.io(stat_); s.io(scy_); s.io(scx_); s.io(ly_); s.io(lyc_);
    s.io(bgp_); s.io(obp0_); s.io(obp1_); s.io(wy_); s.io(wx_); s.io(vbk_); s.io(opri_);
    s.io(dot_); s.io(windowLine_); s.io(windowTriggered_); s.io(statLine_);
    s.io(back_); s.io(front_);
}

void Apu::serialize(StateIO& s) {
    s.io(ch_);
    s.io(regs_);
    s.io(power_);
    s.io(seqStep_);
    s.io(sampleAcc_);
    s.io(capL_); s.io(capR_);
    if (s.loading()) { buffer_.clear(); accL_ = accR_ = 0; accCycles_ = 0; }
}

void Apu::serializeQuirks(StateIO& s) {
    if (s.version() < 2) return;
    s.io(quirks_);
    s.io(accL_); s.io(accR_); s.io(accCycles_);
}

void GameBoy::serialize(StateIO& s) {
    cart_.serialize(s);
    cpu_.serialize(s);
    ppu_.serialize(s);
    apu_.serialize(s);
    s.io(cgbMode_); s.io(doubleSpeed_);
    s.io(wram_); s.io(hram_);
    s.io(wramBank_); s.io(key1_);
    s.io(if_); s.io(ie_); s.io(joyp_); s.io(sb_); s.io(sc_);
    s.io(lastButtons_);
    s.io(mcycles_);
    s.io(divCounter_); s.io(tima_); s.io(tma_); s.io(tac_);
    s.io(timaReloadDelay_); s.io(lastTimerBit_);
    s.io(serialCycles_);
    s.io(dmaActive_); s.io(dmaSource_); s.io(dmaIndex_); s.io(dmaDelay_);
    s.io(hdmaSrc_); s.io(hdmaDst_); s.io(hdmaRemaining_); s.io(hdmaActive_);
    s.io(hdmaRegs_); s.io(rp_); s.io(undoc_);
    apu_.serializeQuirks(s);  // keep last: added in state version 2
}

std::vector<uint8_t> GameBoy::saveState() {
    if (!loaded_) return {};
    StateIO s;
    uint32_t magic = kMagic, version = kVersion, id = romId_;
    s.io(magic); s.io(version); s.io(id);
    s.setVersion(kVersion);
    serialize(s);
    return std::move(s.data());
}

bool GameBoy::loadState(const std::vector<uint8_t>& data) {
    if (!loaded_) return false;
    StateIO s(data);
    uint32_t magic = 0, version = 0, id = 0;
    s.io(magic); s.io(version); s.io(id);
    if (!s.ok() || magic != kMagic || version < kOldestVersion || version > kVersion || id != romId_) return false;
    s.setVersion(version);
    // Load into a scratch copy first so a truncated file can't leave a half-restored machine.
    std::vector<uint8_t> backup = saveState();
    serialize(s);
    if (!s.ok()) {
        StateIO restore(backup);
        uint32_t m = 0, v = 0, i = 0;
        restore.io(m); restore.io(v); restore.io(i);
        restore.setVersion(v);
        serialize(restore);
        return false;
    }
    return true;
}

}  // namespace emu::gb
