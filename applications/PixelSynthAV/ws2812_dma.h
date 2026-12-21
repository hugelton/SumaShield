#pragma once
#include <hardware/pio.h>
#include <hardware/pio_instructions.h>
#include <hardware/dma.h>
#include <hardware/clocks.h>
#include "av_engine.h"

// Non-blocking output. GP8 is BTN B on v0.5: isolate that switch before use.
class MatrixDMA {
  PIO pio = nullptr;
  int sm = -1, channel = -1;
  unsigned offset = 0;
  uint32_t words[av::Pixels]{};
  uint32_t lastStart = 0;
  bool started = false;
public:
  bool begin(unsigned pin) {
    // 800 kHz, 10 cycles/bit, sideset marks the high pulse.
    const uint16_t ins[] = {
      uint16_t(pio_encode_out(pio_x,1) | pio_encode_sideset(1,0) | pio_encode_delay(2)),
      uint16_t(pio_encode_jmp_not_x(3) | pio_encode_sideset(1,1) | pio_encode_delay(2)),
      uint16_t(pio_encode_jmp(0) | pio_encode_sideset(1,1) | pio_encode_delay(3)),
      uint16_t(pio_encode_nop() | pio_encode_sideset(1,0) | pio_encode_delay(3))
    };
    const pio_program_t program = {ins, 4, -1};
    PIO candidates[] = {pio0, pio1};
    for (PIO candidate : candidates) {
      if (!pio_can_add_program(candidate,&program)) continue;
      int possible = pio_claim_unused_sm(candidate,false);
      if (possible < 0) continue;
      pio=candidate; sm=possible; break;
    }
    if (!pio) return false;
    channel=dma_claim_unused_channel(false);
    if(channel<0) { pio_sm_unclaim(pio,sm); pio=nullptr; return false; }
    offset=pio_add_program(pio,&program);
    pio_sm_config config=pio_get_default_sm_config();
    sm_config_set_wrap(&config,offset,offset+3);
    sm_config_set_sideset(&config,1,false,false);
    sm_config_set_sideset_pins(&config,pin);
    sm_config_set_out_shift(&config,false,true,24);
    sm_config_set_fifo_join(&config,PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&config,float(clock_get_hz(clk_sys))/8000000.f);
    pio_gpio_init(pio,pin);
    pio_sm_init(pio,sm,offset,&config);
    pio_sm_set_pins_with_mask(pio,sm,0,1u<<pin);
    pio_sm_set_consecutive_pindirs(pio,sm,pin,1,true);
    pio_sm_set_enabled(pio,sm,true);
    dma_channel_config dc=dma_channel_get_default_config(channel);
    channel_config_set_transfer_data_size(&dc,DMA_SIZE_32);
    channel_config_set_read_increment(&dc,true);
    channel_config_set_write_increment(&dc,false);
    channel_config_set_dreq(&dc,pio_get_dreq(pio,sm,true));
    dma_channel_configure(channel,&dc,&pio->txf[sm],words,0,false);
    return true;
  }
  bool show(const av::RGB *pixels, uint32_t now) {
    // 7.68 ms wire time plus at least 500 us latch. DMA finishes before the FIFO drains.
    if(channel<0 || dma_channel_is_busy(channel) || (started && uint32_t(now-lastStart)<8300)) return false;
    av::limitPower(pixels,words);
    dma_channel_set_read_addr(channel,words,false);
    dma_channel_set_trans_count(channel,av::Pixels,true);
    started=true; lastStart=now;
    return true;
  }
};
