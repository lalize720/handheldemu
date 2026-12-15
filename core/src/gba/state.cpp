// Save states for the Game Boy Advance core.
#include "gba.h"

namespace emu::gba {

namespace {
constexpr uint32_t kMagic = 0x53414748;  // "HGAS"
constexpr uint32_t kVersion = 1;
}  // namespace

void Arm7::serialize(StateIO& s) {
    s.io(r); s.io(cpsr); s.io(halted);
    s.io(bankR13_); s.io(bankR14_); s.io(bankSpsr_);
    s.io(fiqR8_); s.io(usrR8_);
    s.io(pipelineOp_);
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

void Apu::serialize(StateIO& s) {
    psg_.serialize(s);
    s.io(fifo_); s.io(fifoRead_); s.io(fifoCount_); s.io(fifoSample_);
    s.io(seqCycles_); s.io(psgCycles_);
    s.io(sampleAcc_); s.io(capL_); s.io(capR_);
    if (s.loading()) buffer_.clear();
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
    if (s.loading()) updateWaitStates();  // derived from WAITCNT in io_
}

std::vector<uint8_t> Gba::saveState() {
    if (!loaded_) return {};
    StateIO s;
    uint32_t magic = kMagic, version = kVersion, id = romId_;
    s.io(magic); s.io(version); s.io(id);
    serialize(s);
    return std::move(s.data());
}

bool Gba::loadState(const std::vector<uint8_t>& data) {
    if (!loaded_) return false;
    StateIO s(data);
    uint32_t magic = 0, version = 0, id = 0;
    s.io(magic); s.io(version); s.io(id);
    if (!s.ok() || magic != kMagic || version != kVersion || id != romId_) return false;
    std::vector<uint8_t> backup = saveState();
    serialize(s);
    if (!s.ok()) {  // truncated file: put the machine back as it was
        StateIO restore(backup);
        uint32_t m, v, i;
        restore.io(m); restore.io(v); restore.io(i);
        serialize(restore);
        return false;
    }
    return true;
}

}  // namespace emu::gba
