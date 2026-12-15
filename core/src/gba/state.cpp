// Save states for the Game Boy Advance core.
#include "gba.h"

namespace emu::gba {

namespace {
constexpr uint32_t kMagic = 0x53414748;  // "HGAS"
// Version 2 added APU hardware-quirk state, version 3 bus timing state.
// Older states still load.
constexpr uint32_t kVersion = 3;
constexpr uint32_t kOldestVersion = 1;
}  // namespace

void Arm7::serialize(StateIO& s) {
    s.io(r); s.io(cpsr); s.io(halted);
    s.io(bankR13_); s.io(bankR14_); s.io(bankSpsr_);
    s.io(fiqR8_); s.io(usrR8_);
    s.io(pipelineOp_);
}

void Arm7::serializeV3(StateIO& s) {
    s.io(staleOps_); s.io(staleBase_); s.io(staleCount_);
}

void Ppu::serializeV3(StateIO& s) {
    s.io(mosRefX_); s.io(mosRefY_);
}

void Backup::serialize(StateIO& s) {
    s.ioFixed(data_);
    s.io(flashState_);
    s.io(flashIdMode_); s.io(flashErase_); s.io(flashWrite_); s.io(flashBankSelect_);
    s.io(flashBank_);
    s.io(eepromAddrBits_);
    s.io(eepromIn_);
    s.io(eepromReadBuf_);
    s.io(eepromReadPos_);
}

void Rtc::serialize(StateIO& s) {
    s.io(readable_); s.io(pins_); s.io(direction_);
    s.io(transferStep_); s.io(bits_); s.io(bitsRead_); s.io(bytesRemaining_);
    s.io(commandActive_); s.io(command_); s.io(control_); s.io(time_);
}

void Ppu::serialize(StateIO& s) {
    s.io(refX_); s.io(refY_);
    s.io(back_); s.io(front_);
}

void Apu::serializeQuirks(StateIO& s) {
    psg_.serializeQuirks(s);
    if (s.version() < 2) return;
    s.io(accL_); s.io(accR_); s.io(accCycles_);
}

void Apu::serialize(StateIO& s) {
    psg_.serialize(s);
    s.io(fifo_); s.io(fifoRead_); s.io(fifoCount_); s.io(fifoSample_);
    s.io(seqCycles_); s.io(psgCycles_);
    s.io(sampleAcc_); s.io(capL_); s.io(capR_);
    if (s.loading()) { buffer_.clear(); accL_ = accR_ = 0; accCycles_ = 0; }
}

void Gba::serialize(StateIO& s) {
    cpu_.serialize(s);
    ppu_.serialize(s);
    apu_.serialize(s);
    backup_.serialize(s);
    rtc_.serialize(s);
    s.io(ewram_); s.io(iwram_); s.io(io_); s.io(pal_); s.io(vram_); s.io(oam_);
    s.io(biosLatch_); s.io(intrWaitActive_);
    s.io(lineCycles_); s.io(vcount_);
    s.io(timers_); s.io(dma_);
    apu_.serializeQuirks(s);  // added in state version 2
    if (s.version() >= 3) {
        cpu_.serializeV3(s);
        ppu_.serializeV3(s);
        // time_ is not saved, so keep the interrupt delay relative to it.
        uint64_t irqWait = irqReadyTime_ > time_ ? irqReadyTime_ - time_ : 0;
        s.io(irqWait);
        if (s.loading()) irqReadyTime_ = time_ + irqWait;
        s.io(timerSynced_);
        s.io(lastFetch_); s.io(dataSinceFetch_);
        s.io(pfAddr_); s.io(pfCount_); s.io(pfFill_);
    } else if (s.loading()) {
        cpu_.staleCount_ = 0;
        irqReadyTime_ = time_; timerSynced_ = 0;
        lastFetch_ = pfAddr_ = kNoAddr; dataSinceFetch_ = true; pfCount_ = pfFill_ = 0;
    }
    if (s.loading()) updateWaitStates();  // derived from WAITCNT in io_
}

std::vector<uint8_t> Gba::saveState() {
    if (!loaded_) return {};
    StateIO s;
    uint32_t magic = kMagic, version = kVersion, id = romId_;
    s.io(magic); s.io(version); s.io(id);
    s.setVersion(kVersion);
    serialize(s);
    return std::move(s.data());
}

bool Gba::loadState(const std::vector<uint8_t>& data) {
    if (!loaded_) return false;
    StateIO s(data);
    uint32_t magic = 0, version = 0, id = 0;
    s.io(magic); s.io(version); s.io(id);
    if (!s.ok() || magic != kMagic || version < kOldestVersion || version > kVersion || id != romId_) return false;
    s.setVersion(version);
    std::vector<uint8_t> backup = saveState();
    serialize(s);
    if (!s.ok()) {  // truncated file: put the machine back as it was
        StateIO restore(backup);
        uint32_t m = 0, v = 0, i = 0;
        restore.io(m); restore.io(v); restore.io(i);
        restore.setVersion(v);
        serialize(restore);
        return false;
    }
    return true;
}

}  // namespace emu::gba
