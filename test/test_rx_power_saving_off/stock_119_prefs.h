#pragma once

// /prefs.json as MeshCore 1.19 writes it: the 1.18 file of stock_118_prefs.h plus what 1.19 added
// (src/helpers/CommonCLI.h at repeater-v1.19.0): the read-only password and two GPS keys (two more are written only by a GPS_GUARD build).
static const char* const STOCK_119 =
  "{name:\"Test node\",pass:\"\",guest:\"\",ro_pass:\"\",owner:\"\",adv_int:1,f_adv_int:12,lat:57.780000,lon:14.160000,radio:{freq:869.6180,bw:62.5000,sf:8,cr:8,cad:0,int_thr:0,rxgain:1,fem_rxgain:1,fem_txgain:0,tx:22,af:1.0000,rxdelay:0,f_txdelay:0.5000,d_txdelay:0.3000,agc_int:0,hash_mode:0,multi_ack:0},bridge:{en:0,delay:0,src:0,baud:0,ch:0,secret:\"\"},gps:{en:0,int:0,period:0,adv_loc:0,ffix:-1},repeat:{disable:0,f_max:0,f_max_uns:0,f_max_adv:0,loop:0},room:{rd_only:0},power:{adc_mult:0,pwr_sav_en:0},custom:{}}";
