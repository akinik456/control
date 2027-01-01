#pragma once
#include <stdint.h>

// Independent commissioning session. Caller serializes all access.
enum class PlcTestMode : uint8_t { None=0, Inputs=1, Outputs=2, Program=3 };
struct PlcTestSnapshot {
    PlcTestMode mode;
    bool hold;
    uint32_t physicalInputs, effectiveInputs, programOutputs, physicalOutputs;
    uint32_t markers, forceMask, forceValues;
};
class CommissioningTest {
    PlcTestMode mode_ = PlcTestMode::None;
    uint32_t last_ = 0, forceMask_ = 0, forceValues_ = 0, outputs_ = 0;
public:
    static constexpr uint32_t LeaseMs = 10000;
    PlcTestMode mode() const { return mode_; }
    bool active() const { return mode_ != PlcTestMode::None; }
    bool expired(uint32_t now) const { return active() && uint32_t(now-last_) >= LeaseMs; }
    bool begin(PlcTestMode mode, uint32_t now) {
        if (active() || mode<PlcTestMode::Inputs || mode>PlcTestMode::Program) return false;
        mode_=mode; last_=now; forceMask_=forceValues_=outputs_=0; return true;
    }
    void end() { mode_=PlcTestMode::None; forceMask_=forceValues_=outputs_=0; }
    bool touch(uint32_t now) { if (!active() || expired(now)) return false; last_=now; return true; }
    // source 0=physical, 1=forced OFF, 2=forced ON.
    bool setInput(uint8_t index, uint8_t source, uint8_t count, uint32_t now) {
        if(mode_!=PlcTestMode::Program || index>=count || index>=32 || source>2 || !touch(now))return false;
        const uint32_t bit=uint32_t(1)<<index;
        if(!source){forceMask_&=~bit;forceValues_&=~bit;}
        else {forceMask_|=bit; if(source==2)forceValues_|=bit;else forceValues_&=~bit;}
        return true;
    }
    bool setOutput(uint8_t index, bool on, uint8_t count, uint32_t now) {
        if(mode_!=PlcTestMode::Outputs || index>=count || index>=32 || !touch(now))return false;
        const uint32_t bit=uint32_t(1)<<index;
        if(on)outputs_|=bit;else outputs_&=~bit;return true;
    }
    uint32_t effective(uint32_t physical) const { return (physical&~forceMask_) | (forceValues_&forceMask_); }
    uint32_t drive(uint32_t now) const { return mode_==PlcTestMode::Outputs&&!expired(now)?outputs_:0; }
    uint32_t forceMask() const {return forceMask_;}
    uint32_t forceValues() const {return forceValues_;}
};
