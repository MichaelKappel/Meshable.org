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
#include "meshable/contacts/app.hpp"
#include "meshable/ui/render.hpp"
#include "meshable/version.hpp"
#include "idf_sx1262.hpp"
#include <atomic>
#include <optional>

// LILYGO T-Deck Plus only. Shared SPI flash peripherals remain deselected.
// The C3 keyboard owns address 0x55. Never use Pager power drivers here.
namespace meshable::deck {
// Trackball: hall-sensor pulses on GPIO 3 (up), 15 (down), 1 (left) and
// 2 (right), active low with pull-ups, as in LilyGoLib (pins_arduino.h,
// rev 7d81fa3) and Meshtastic's T-Deck variant (TB_UP/DOWN/LEFT/RIGHT,
// FALLING, threshold 3). The ISR only counts; the loop decides. The GPIO ISR
// service is installed without ESP_INTR_FLAG_IRAM, so the handler stays in
// flash and is simply deferred while flash is busy.
namespace trackball {
inline constexpr int pins[4] = {3, 15, 1, 2};  // up, down, left, right
inline std::atomic<std::uint32_t> pulses[4];
inline void on_pulse(void* arg) {
    pulses[reinterpret_cast<std::uintptr_t>(arg)].fetch_add(1, std::memory_order_relaxed);
}
inline constexpr std::uint32_t threshold = 3;
inline constexpr std::int64_t settle_us = 400000;  // forget partial rolls
}  // namespace trackball

class Session final : public native_radio::RadioBoard {
    portable::Service storage_;
    spi_device_handle_t lcd_{},radio_{};
    bool started_{};
    i2c_master_bus_handle_t bus_{};
    i2c_master_dev_handle_t keys_{};
    using Line=std::array<char,ui::line_bytes+1>;
    std::array<Line,15> rows_{},painted_{};
    std::array<ui::Role,15> roles_{},painted_role_{};
    std::uint8_t tone_{ui::mint},painted_tone_{ui::mint};
    ui::Screen screen_{};
    std::array<ui::Pixel,320*4> strip_{};
    std::array<char,321> draft_{},note_{};
    std::size_t used_{};
    std::int64_t last_input_{};
    bool draining_{},reading_{},down_{},lit_{},keyboard_ok_{},saved_{},trackball_ok_{};
    contacts::App* app_{};
    std::uint32_t attention_{};
    std::array<std::uint32_t,4> roll_{};
    std::int64_t last_roll_{};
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
    // One text row through the shared renderer, in four-scanline strips.
    bool draw(unsigned row){
        const unsigned y=row*16;
        const std::uint8_t xs[]={0,0,1,63},ys[]={0,static_cast<std::uint8_t>(y),0,static_cast<std::uint8_t>(y+15)};
        if(!cmd(0x2a)||!send(true,xs,4)||!cmd(0x2b)||!send(true,ys,4)||!cmd(0x2c))return false;
        for(unsigned strip=0;strip<16;strip+=4){
            ui::render_row(ui::deck,ui::night,std::string_view(rows_[row].data(),rows_[row].size()),roles_[row],strip,4,strip_.data(),tone_);
            for(unsigned i=0;i<strip_.size();++i){pixels_[2*i]=strip_[i]>>8;pixels_[2*i+1]=strip_[i]&255;}
            if(!send(true,pixels_.data(),pixels_.size()))return false;
        }
        painted_[row]=rows_[row];painted_role_[row]=roles_[row];return true;
    }
    bool paint(bool all){
        if(tone_!=painted_tone_){all=true;painted_tone_=tone_;}  // a new section repaints every row
        for(unsigned n=0;n<15;++n)
            if((all||rows_[n]!=painted_[n]||roles_[n]!=painted_role_[n])&&!draw(n))return false;
        return true;
    }
    // SD profile setup is a list item, not a long press.
    bool sd_setup()const{return storage_.present()&&storage_.book.menu()&&!storage_.book.active();}
    void line(unsigned n,const char* s){
        std::memcpy(rows_[n].data(),s,std::min<std::size_t>(40,std::strlen(s)));
    }
    bool app_screen()const{return app_&&app_->active()&&!storage_.book.active();}
    bool render(bool all=false){
        rows_={};roles_.fill(ui::Role::text);tone_=ui::mint;
        if(app_screen()){
            app_->draw(screen_);
            tone_=screen_.tone;
            for(unsigned i=0;i<screen_.count&&i<13;++i){rows_[i]=screen_.rows[i].text;roles_[i]=screen_.rows[i].role;}
            // Status chips (Bluetooth, LoRa) left, version right; the words say it all.
            char chips[ui::line_bytes+1],version[16];
            app_->status_line(chips,sizeof chips);
            std::snprintf(version,sizeof version,"v%s ",meshable::version_text);
            ui::Line l{};ui::spread(l,ui::Role::muted,chips,version);
            rows_[13].fill(0);std::memcpy(rows_[13].data(),l.text.data(),l.size());roles_[13]=ui::Role::muted;
            const char* problem=!keyboard_ok_?" Keyboard unavailable":!trackball_ok_?" Trackball unavailable":
                storage_.unavailable()?" SD unavailable - notes in RAM only":nullptr;
            if(problem){line(14,problem);roles_[14]=ui::Role::warn;}
            return paint(all);
        }
        if(storage_.book.active()){
            storage_.book.draw(storage_.rows,false);
            for(unsigned i=0;i<storage_.rows.size();++i)std::memcpy(rows_[i].data(),storage_.rows[i].data(),std::min(rows_[i].size(),storage_.rows[i].size()));
            roles_[0]=ui::Role::title;
            if(!keyboard_ok_){line(13,"Keyboard unavailable");roles_[13]=ui::Role::warn;}
            return paint(all);
        }
        line(0," Meshable OS   |   T-Deck Plus");roles_[0]=ui::Role::title;
        line(1," Notes   /   LoRa and GNSS off");roles_[1]=ui::Role::strong;
        if(app_)line(3," Trackball left: Bluetooth contacts");
        line(2,reading_?" Saved note   /   RAM only":" Local draft   /   RAM only");roles_[2]=ui::Role::strong;
        const auto& src=reading_?note_:draft_;
        for(unsigned i=0;i<320&&src[i];++i)rows_[4+i/40][i%40]=src[i];
        if(!reading_&&used_<320)rows_[4+used_/40][used_%40]='_';
        if(reading_&&!saved_)line(4," No note saved yet.");
        line(12,!keyboard_ok_?" Keyboard unavailable":reading_?" Click trackball to resume editing":
            used_==320?" Draft full   /   Backspace to edit":" Enter saves one note in RAM");
        line(13,reading_?" Typing resumes your draft":" Click trackball to view saved note");
        line(14,storage_.unavailable()?" SD unavailable - RAM only":sd_setup()?" SD card: Left, then Set up SD card":" Restart clears the draft and note");
        for(unsigned n=12;n<15;++n)roles_[n]=ui::Role::hint;
        if(!keyboard_ok_)roles_[12]=ui::Role::warn;
        if(storage_.unavailable())roles_[14]=ui::Role::warn;
        return paint(all);
    }
    // One trackball step from the pulse counts, or nothing yet.
    std::optional<contacts::Key> roll(std::int64_t now){
        bool moved=false;
        for(unsigned i=0;i<4;++i){
            const auto n=trackball::pulses[i].exchange(0,std::memory_order_relaxed);
            if(n){roll_[i]+=n;moved=true;}
        }
        if(moved)last_roll_=now;
        else if(now-last_roll_>trackball::settle_us)roll_={};
        unsigned best=0;
        for(unsigned i=1;i<4;++i)if(roll_[i]>roll_[best])best=i;
        if(roll_[best]<trackball::threshold)return std::nullopt;
        roll_={};
        constexpr contacts::Key keys[4]={contacts::Key::up,contacts::Key::down,contacts::Key::back,contacts::Key::select};
        return keys[best];
    }
    bool start_trackball(){
        gpio_config_t c{};
        for(const int p:trackball::pins)c.pin_bit_mask|=1ULL<<p;
        c.mode=GPIO_MODE_INPUT;c.pull_up_en=GPIO_PULLUP_ENABLE;c.intr_type=GPIO_INTR_NEGEDGE;
        if(gpio_config(&c)!=ESP_OK)return false;
        const auto e=gpio_install_isr_service(0);
        if(e!=ESP_OK&&e!=ESP_ERR_INVALID_STATE)return false;
        for(std::uintptr_t i=0;i<4;++i)
            if(gpio_isr_handler_add(pin(trackball::pins[i]),trackball::on_pulse,reinterpret_cast<void*>(i))!=ESP_OK)return false;
        return true;
    }
    // Keys and trackball for the Bluetooth contacts app.
    void app_input(bool click,bool ok,std::uint8_t key,std::optional<contacts::Key> dir,std::uint64_t now_ms){
        using K=contacts::Key;
        if(click)app_->input(K::select,0,now_ms);
        if(dir)app_->input(*dir,0,now_ms);
        if(ok&&key){
            if(key==13||key==10)app_->input(K::select,0,now_ms);
            else if(key==8||key==127)app_->input(K::erase,0,now_ms);
            else if(key>=32&&key<=126)app_->input(K::character,static_cast<char>(key),now_ms);
        }
        (void)app_->take_extra();  // leaving the app shows the notes
        if(app_->take_extra2()&&sd_setup())storage_.book.show();
    }
public:
    explicit Session(contacts::App* app=nullptr):app_(app){}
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
        // SX1262 (CS 9, mode 0, 8 MHz) on the same bus; idle until LoRa is set up.
        spi_device_interface_config_t radio{};radio.clock_speed_hz=8000000;radio.spics_io_num=9;radio.queue_size=1;
        if(spi_bus_add_device(SPI2_HOST,&radio,&radio_)!=ESP_OK)radio_=nullptr;
        wait(160);
        if(!cmd(0x11))return false;
        wait(130);
        if(!reg(0x3a,0x55)||!reg(0x36,0x60)||!cmd(0x21)||!cmd(0x13)||!cmd(0x29))return false;
        wait(30);
        i2c_master_bus_config_t b{};b.i2c_port=I2C_NUM_0;b.clk_source=I2C_CLK_SRC_DEFAULT;
        b.sda_io_num=pin(18);b.scl_io_num=pin(8);b.glitch_ignore_cnt=7;b.flags.enable_internal_pullup=true;
        i2c_device_config_t k{};k.dev_addr_length=I2C_ADDR_BIT_LEN_7;k.device_address=0x55;k.scl_speed_hz=100000;
        keyboard_ok_=i2c_new_master_bus(&b,&bus_)==ESP_OK&&i2c_master_bus_add_device(bus_,&k,&keys_)==ESP_OK;
        trackball_ok_=start_trackball();
        if(app_){app_->set_extra("Notes (RAM only)");app_->show();}
        if(!render(true)||gpio_set_level(pin(42),1)!=ESP_OK)return false;
        lit_=true;started_=true;last_input_=esp_timer_get_time();return true;
    }
    // LoRa radio owner (idf_sx1262.hpp): same task, after start().
    bool radio_ready()noexcept override{return started_&&radio_;}
    spi_device_handle_t radio_spi()noexcept override{return radio_;}
    bool radio_power(bool)noexcept override{return true;}  // powered with the peripherals (GPIO 10)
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
        const auto now_ms=static_cast<std::uint64_t>(now)/1000;
        const auto dir=trackball_ok_?roll(now):std::nullopt;
        // Bluetooth runs every loop, screen on or off. A new message lights
        // the screen; any change on the visible app screen repaints it.
        bool message=false;
        if(app_){
            app_->set_extra2(sd_setup()?"Set up SD card":nullptr);
            app_->service(now_ms);
            if(app_->attention()!=attention_){attention_=app_->attention();message=true;}
            if(app_screen())changed=true;
        }
        if(storage_.poll(now_ms))changed=true;
        if(storage_.boundary())draining_=true;
        if(draining_){
            if(!pressed&&!down_&&ok&&!key)draining_=false;
            return !lit_||!changed||render();
        }
        if(click||(ok&&key)||dir||message){
            last_input_=now;
            if(!lit_){
                if(!render()||gpio_set_level(pin(42),1)!=ESP_OK)return false;
                lit_=true;
                return true;  // the waking input is not acted on
            }
        }else if(!lit_)return true;
        else if(!pressed&&now-last_input_>=60000000){
            if(gpio_set_level(pin(42),0)!=ESP_OK)return false;
            storage_.book.cancel_setup();lit_=false;
            return true;
        }
        if(app_screen()){
            app_input(click,ok,key,dir,now_ms);
            return render();
        }
        if(app_&&dir==contacts::Key::back&&!storage_.book.active()){
            app_->show();
            return render();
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
