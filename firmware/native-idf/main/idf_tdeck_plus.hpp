#pragma once
#include "display/raster.hpp"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <cstring>
#include "esp_timer.h"
#include "idf_portable.hpp"

// LILYGO T-Deck Plus only. Shared SPI flash peripherals remain deselected.
// The C3 keyboard owns address 0x55. Never use Pager power drivers here.
namespace meshable::deck {
class Session {
    portable::Service storage_;
    spi_device_handle_t lcd_{};
    i2c_master_bus_handle_t bus_{};
    i2c_master_dev_handle_t keys_{};
    using Line=std::array<char,41>;
    std::array<Line,15> rows_{},painted_{};
    std::array<char,321> draft_{},note_{};
    std::size_t used_{};
    std::int64_t last_input_{};
    bool draining_{},pending_click_{},reading_{},down_{},lit_{},keyboard_ok_{},saved_{};
    unsigned stable_{};
    alignas(4) std::array<std::uint8_t,320*2*4> pixels_{};
    static gpio_num_t pin(int n){return static_cast<gpio_num_t>(n);}
    static bool output(int n,int value){
        gpio_config_t c{};c.mode=GPIO_MODE_OUTPUT;c.pin_bit_mask=1ULL<<n;
        return gpio_set_level(pin(n),value)==ESP_OK&&gpio_config(&c)==ESP_OK;
    }
    static void wait(unsigned ms){vTaskDelay(pdMS_TO_TICKS(ms)+1);}
    bool send(bool data,const void* p,unsigned size){
        spi_transaction_t t{};t.tx_buffer=p;t.length=size*8;
        return gpio_set_level(pin(11),data)==ESP_OK&&spi_device_polling_transmit(lcd_,&t)==ESP_OK;
    }
    bool cmd(std::uint8_t op){return send(false,&op,1);}
    bool reg(std::uint8_t op,std::uint8_t val){return cmd(op)&&send(true,&val,1);}
    bool draw(unsigned row){
        using namespace pager_display;
        const unsigned y=row*16;
        const std::uint8_t xs[]={0,0,1,63},ys[]={0,static_cast<std::uint8_t>(y),0,static_cast<std::uint8_t>(y+15)};
        if(!cmd(0x2a)||!send(true,xs,4)||!cmd(0x2b)||!send(true,ys,4)||!cmd(0x2c))return false;
        for(unsigned strip=0;strip<16;strip+=4){
            for(unsigned dy=0;dy<4;++dy)for(unsigned x=0;x<320;++x){
                const unsigned sy=strip+dy,c=static_cast<unsigned char>(rows_[row][x/8]),sx=x%8;
                const bool ink=c>=32&&c<=126&&sy>=1&&sy<=14&&sx>=1&&sx<=5&&
                    (font[c-32][(sy-1)/2]&(16u>>sx));
                const auto color=ink?(row<3?accent:foreground):(row==0?header:background);
                const auto i=(dy*320+x)*2;
                pixels_[i]=color>>8;pixels_[i+1]=color&255;
            }
            if(!send(true,pixels_.data(),pixels_.size()))return false;
        }
        painted_[row]=rows_[row];return true;
    }
    void line(unsigned n,const char* s){
        std::memcpy(rows_[n].data(),s,std::min<std::size_t>(40,std::strlen(s)));
    }
    bool render(bool all=false){
        rows_={};
        if(storage_.book.active()){
            storage_.book.draw(storage_.rows,false);
            for(unsigned i=0;i<storage_.rows.size();++i)rows_[i]=storage_.rows[i];
            if(!keyboard_ok_)line(13,"Keyboard unavailable");
            for(unsigned n=0;n<15;++n)if((all||rows_[n]!=painted_[n])&&!draw(n))return false;
            return true;
        }
        line(0," Meshable OS   |   T-Deck Plus   915");
        line(1," Offline   /   Radio and GNSS off");
        line(2,reading_?" Saved note   /   RAM only":" Local draft   /   RAM only");
        const auto& src=reading_?note_:draft_;
        for(unsigned i=0;i<320&&src[i];++i)rows_[4+i/40][i%40]=src[i];
        if(!reading_&&used_<320)rows_[4+used_/40][used_%40]='_';
        if(reading_&&!saved_)line(4," No note saved yet.");
        line(12,!keyboard_ok_?" Keyboard unavailable":reading_?" Click trackball to resume editing":
            used_==320?" Draft full   /   Backspace to edit":" Enter saves one note in RAM");
        line(13,reading_?" Typing resumes your draft":" Click trackball to view saved note");
        line(14,storage_.unavailable()?" SD unavailable - RAM only":storage_.present()&&storage_.book.menu()?" Hold trackball for SD menu":" Restart clears the draft and note");
        for(unsigned n=0;n<15;++n)if((all||rows_[n]!=painted_[n])&&!draw(n))return false;
        return true;
    }
public:
    void dark(){storage_.stop();if(lit_)gpio_set_level(pin(42),0);lit_=false;}
    bool start(){
        if(!output(42,0)||!output(9,1)||!output(39,1)||!output(12,1)||
           !output(11,0)||!output(10,1))return false;
        wait(250);
        gpio_config_t button{};button.pin_bit_mask=1;button.mode=GPIO_MODE_INPUT;
        button.pull_up_en=GPIO_PULLUP_ENABLE;
        if(gpio_config(&button)!=ESP_OK)return false;
        down_=gpio_get_level(pin(0))==0;
        spi_bus_config_t spi{};spi.mosi_io_num=41;spi.miso_io_num=38;spi.sclk_io_num=40;
        spi.quadwp_io_num=spi.quadhd_io_num=spi.data4_io_num=spi.data5_io_num=spi.data6_io_num=spi.data7_io_num=-1;
        spi.max_transfer_sz=pixels_.size();
        spi_device_interface_config_t dev{};dev.clock_speed_hz=20000000;dev.spics_io_num=12;dev.queue_size=1;
        if(spi_bus_initialize(SPI2_HOST,&spi,SPI_DMA_CH_AUTO)!=ESP_OK)return false;
        if(!storage_.start(39)&&!output(39,1))return false;
        if(spi_bus_add_device(SPI2_HOST,&dev,&lcd_)!=ESP_OK||!cmd(1))return false;
        wait(160);
        if(!cmd(0x11))return false;
        wait(130);
        if(!reg(0x3a,0x55)||!reg(0x36,0x60)||!cmd(0x21)||!cmd(0x13)||!cmd(0x29))return false;
        wait(30);
        i2c_master_bus_config_t b{};b.i2c_port=I2C_NUM_0;b.clk_source=I2C_CLK_SRC_DEFAULT;
        b.sda_io_num=pin(18);b.scl_io_num=pin(8);b.glitch_ignore_cnt=7;b.flags.enable_internal_pullup=true;
        i2c_device_config_t k{};k.dev_addr_length=I2C_ADDR_BIT_LEN_7;k.device_address=0x55;k.scl_speed_hz=100000;
        keyboard_ok_=i2c_new_master_bus(&b,&bus_)==ESP_OK&&i2c_master_bus_add_device(bus_,&k,&keys_)==ESP_OK;
        if(!render(true)||gpio_set_level(pin(42),1)!=ESP_OK)return false;
        lit_=true;last_input_=esp_timer_get_time();return true;
    }
    bool step(){
        const bool pressed=gpio_get_level(pin(0))==0;
        bool changed=false,click=false;
        if(pressed==down_)stable_=0;
        else if(++stable_>=2){
            down_=pressed;stable_=0;
            click=pressed;
        }
        std::uint8_t key{};
        const bool ok=keys_&&i2c_master_receive(keys_,&key,1,20)==ESP_OK;
        if(ok!=keyboard_ok_){keyboard_ok_=ok;changed=true;}
        const auto now=esp_timer_get_time();
        if(now<last_input_)return false;
        if(storage_.poll(static_cast<std::uint64_t>(now)/1000))changed=true;
        if(storage_.boundary()){draining_=true;pending_click_=false;}
        if(draining_){
            if(!pressed&&!down_&&ok&&!key)draining_=false;
            return !lit_||!changed||render();
        }
        if(click||(ok&&key)){
            last_input_=now;
            if(!lit_){
                if(!render()||gpio_set_level(pin(42),1)!=ESP_OK)return false;
                lit_=true;
                return true;
            }
        }else if(!lit_)return true;
        else if(!pressed&&now-last_input_>=60000000){
            if(gpio_set_level(pin(42),0)!=ESP_OK)return false;
            storage_.book.cancel_setup();lit_=false;
            return true;
        }
        // A long press opens setup without also switching the local view.
        if(!storage_.book.active()&&storage_.present()&&storage_.book.menu()){
            if(click){pending_click_=true;click=false;}
            if(pending_click_&&down_&&now-last_input_>=1200000){
                pending_click_=false;storage_.book.show();return render();
            }
            if(pending_click_&&!down_){pending_click_=false;click=true;}
        }
        if(storage_.book.active()){
            if(click||(ok&&key)){
                portable::Profile local{};
                if(storage_.book.menu()){local.note=note_;local.draft=draft_;local.reading=reading_;}
                storage_.book.input(ok?key:0,click,static_cast<std::uint64_t>(now)/1000,&local);
                changed=true;
            }
            return !changed||render();
        }
        if(click){reading_=!reading_;changed=true;}
        if(ok&&key){
            if(key==13||key==10){
                if(!reading_&&used_){note_=draft_;saved_=true;draft_={};used_=0;}
                reading_=true;
            }else if(key==8||key==127){
                reading_=false;if(used_)draft_[--used_]=0;
            }else if(key>=32&&key<=126&&used_<320){
                reading_=false;draft_[used_++]=static_cast<char>(key);
            }
            changed=true;
        }
        return !changed||render();
    }
    const auto& screen()const{return rows_;}
};
}
