#pragma once

#include "BaseSerialInterface.h"
#ifdef LOU_COMPANION
  #include "SerialTakeover.h"   // one app at a time, the newest takes over
#endif

// lou: a board library may #define NONE (the Heltec Mesh Solar's meshsolar logger does), which
// breaks InterfaceType::NONE below; stock 1.19 does not build that companion for this reason.
#pragma push_macro("NONE")
#undef NONE

#ifndef MAX_INTERFACES
  // ble, usb, wifi, ethernet
  #define MAX_INTERFACES 4
#endif

enum class InterfaceType : uint8_t {
  NONE,
  Bluetooth,
  USB,
  WiFi,
  Ethernet,
  HardwareSerial
};

class MultiSerialInterface : public BaseSerialInterface {
private:

  struct RegisteredInterface {
    InterfaceType type = InterfaceType::NONE;
    BaseSerialInterface* instance = nullptr;
  };

  bool _enabled = false;
  RegisteredInterface _interfaces[MAX_INTERFACES] = {};
#ifdef LOU_COMPANION
  SerialTakeover _takeover;
  static bool knowsItsPeer(InterfaceType t) { return t != InterfaceType::USB && t != InterfaceType::HardwareSerial; }
  BaseSerialInterface* activeInterface() const {
    int a = _takeover.active();
    return (a >= 0 && _interfaces[a].instance && _interfaces[a].instance->isEnabled()) ? _interfaces[a].instance : nullptr;
  }
#endif

public:
  bool addInterface(InterfaceType type, BaseSerialInterface* iface) {
    // make sure an interface was provided
    if(iface == nullptr){
      return false;
    }

    // put it in the first free slot
    for(int i = 0; i < MAX_INTERFACES; i++){
      if(_interfaces[i].instance == nullptr){
        _interfaces[i].instance = iface;
        _interfaces[i].type = type;
        return true;
      }
    }

    // no free slots available
    return false;
  }

  bool removeInterface(BaseSerialInterface* iface) {
    // make sure an interface was provided
    if(iface == nullptr){
      return false;
    }

    // find and remove interface
    for(int i = 0; i < MAX_INTERFACES; i++){
      if(_interfaces[i].instance == iface){
        _interfaces[i] = {};
#ifdef LOU_COMPANION
        _takeover.gone(i);
#endif
        return true;
      }
    }

    // interface not found
    return false;
  }

  void enableBluetooth() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        iface.instance->enable();
      }
    }
  }

  void disableBluetooth() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        iface.instance->disable();
      }
    }
  }

  bool isBluetoothEnabled() {
    for(auto iface : _interfaces){
      if(iface.instance && iface.type == InterfaceType::Bluetooth){
        return iface.instance->isEnabled();
      }
    }
    return false; 
  }

  // enable all interfaces
  void enable() override {
    _enabled = true;
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->enable();
      }
    }
  }

  // disable all interfaces
  void disable() override {
    _enabled = false;
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->disable();
      }
    }
  }

  bool isEnabled() const override { 
    return _enabled; 
  }

  bool isConnected() const override {
    // not connected when disabled
    if(!_enabled){
      return false;
    }
#ifdef LOU_COMPANION
    return activeInterface() != nullptr;
#endif
    
    // check if any interface is connected
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isConnected()) {
        return true;
      }
    }

    // nothing connected
    return false;
  }

  // loop all interfaces
  void loop() override {
    for(auto iface : _interfaces){
      if(iface.instance){
        iface.instance->loop();
      }
    }
#ifdef LOU_COMPANION
    for(int i = 0; i < MAX_INTERFACES; i++){
      BaseSerialInterface* inst = _interfaces[i].instance;
      if(!inst) continue;
      if(!inst->isEnabled()) { _takeover.gone(i); continue; }
      _takeover.seen(i, knowsItsPeer(_interfaces[i].type), inst->isConnected());
    }
#endif
  }

  bool isWriteBusy() const override {
    // not busy when disabled
    if(!_enabled){
      return false;
    }
#ifdef LOU_COMPANION
    { BaseSerialInterface* a = activeInterface(); return a && a->isWriteBusy(); }
#endif

    // check if any interface is busy
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isEnabled() && iface.instance->isWriteBusy()){
        return true;
      }
    }

    // nothing busy
    return false;
  }

  size_t writeFrame(const uint8_t src[], size_t len) override {
    // don't write when disabled or nothing provided
    if(!_enabled || len == 0){
      return 0;
    }
#ifdef LOU_COMPANION
    { BaseSerialInterface* a = activeInterface(); return a ? a->writeFrame(src, len) : 0; }
#endif

    // write frame to all enabled interfaces
    bool allSuccessful = true;
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isEnabled()){
        if(iface.instance->writeFrame(src, len) != len){
          allSuccessful = false;
        }
      }
    }

    // report success if all writes completed successfully
    return allSuccessful ? len : 0; 
  }

  size_t checkRecvFrame(uint8_t dest[]) override {
    // don't read when disabled
    if(!_enabled){
      return 0;
    }

    // try to read a frame from any enabled interface
#ifdef LOU_COMPANION
    for(int i = 0; i < MAX_INTERFACES; i++){
      BaseSerialInterface* inst = _interfaces[i].instance;
      if(inst && inst->isEnabled()){
        size_t frameSize = inst->checkRecvFrame(dest);
        if(frameSize > 0){
          _takeover.frameFrom(i);
          return frameSize;
        }
      }
    }
    return 0;
#endif
    for(auto iface : _interfaces){
      if(iface.instance && iface.instance->isEnabled()){
        size_t frameSize = iface.instance->checkRecvFrame(dest);
        if(frameSize > 0){
          return frameSize; 
        }
      }
    }

    // no frame received
    return 0;
  }

};

#pragma pop_macro("NONE")
