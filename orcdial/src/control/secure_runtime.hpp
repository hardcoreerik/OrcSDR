#pragma once
#include "secure_session.hpp"
#include "link_policy.hpp"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <nvs.h>
#ifndef ORC_SECURE_USE_PSA
#include <mbedtls/ctr_drbg.h>
#endif
#if CONFIG_IDF_TARGET_ESP32P4
#include <esp_heap_caps.h>
#include <bootloader_random.h>
#include <freertos/idf_additions.h>
#endif
#include <atomic>

namespace orc::secure {
#ifdef ORC_SECURE_USE_PSA
// AES-256-CTR-DRBG (SP 800-90A, no derivation function, no reseed),
// replacing mbedtls_ctr_drbg, which mbedTLS 4 removed. Seeded once from
// hardware entropy captured while the P4 SAR entropy source is enabled,
// exactly as the legacy DRBG was. Output is not bit-identical to mbedTLS
// (personalization handling differs); it never has to match a peer.
struct CtrDrbg {
  uint8_t key[32]{},v[16]{};
  bool seed(const unsigned char* entropy,size_t entropy_n,const unsigned char* personal,size_t personal_n) {
    if(entropy_n!=48)return false;
    uint8_t material[48];
    std::memcpy(material,entropy,48);
    for(size_t i=0;i<personal_n && i<48;++i)material[i]^=personal[i];
    std::memset(key,0,sizeof key);std::memset(v,0,sizeof v);
    const bool ok=update(material);
    wipe(material,sizeof material);
    return ok;
  }
  bool generate(unsigned char* out,size_t n) {
    const psa_key_id_t id=detail::import_aes_key(key,256,PSA_ALG_ECB_NO_PADDING);
    if(id==PSA_KEY_ID_NULL)return false;
    bool ok=true;
    while(ok && n) {
      increment();
      uint8_t block[16];
      ok=detail::aes_ecb_encrypt(id,v,block);
      const size_t take=n<16?n:16;
      if(ok)std::memcpy(out,block,take);
      wipe(block,sizeof block);
      out+=take;n-=take;
    }
    psa_destroy_key(id);
    if(ok)ok=update(nullptr);
    return ok;
  }
  void clear(){wipe(key,sizeof key);wipe(v,sizeof v);}
 private:
  void increment(){for(int i=15;i>=0;--i)if(++v[i])break;}
  bool update(const uint8_t* material) {
    const psa_key_id_t id=detail::import_aes_key(key,256,PSA_ALG_ECB_NO_PADDING);
    if(id==PSA_KEY_ID_NULL)return false;
    uint8_t temp[48];
    bool ok=true;
    for(int i=0;i<3 && ok;++i){increment();ok=detail::aes_ecb_encrypt(id,v,temp+i*16);}
    psa_destroy_key(id);
    if(ok && material)for(int i=0;i<48;++i)temp[i]^=material[i];
    if(ok){std::memcpy(key,temp,32);std::memcpy(v,temp+32,16);}
    wipe(temp,sizeof temp);
    return ok;
  }
};
#endif
enum class Action : uint8_t { pair, cancel, confirm, connect, disconnect, forget, forget_repair, boot };
class Runtime {
 public:
  using Transmit=bool (*)(const uint8_t*,const uint8_t*);
  using Scan=void (*)(uint8_t);
  using Evidence=bool (*)(); // true while the peer acknowledges our unicast frames
  // P4 has no local Wi-Fi RF entropy source. Call this before M5/ADC/audio
  // initialization, seed a DRBG while SAR entropy is enabled, then release it.
  bool prepare_entropy() {
    if(entropy_ready_)return true;
#ifdef ORC_SECURE_USE_PSA
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_enable();
#endif
    // Initialize PSA while SAR entropy is available so its RNG seeding
    // benefits too; a no-op if IDF already initialized it at startup.
    const bool psa_ok=psa_crypto_init()==PSA_SUCCESS;
    unsigned char entropy[48];
    hardware_entropy(nullptr,entropy,sizeof entropy);
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_disable();
#endif
    const unsigned char domain[]="OrcDial protocol 4";
    entropy_ready_=psa_ok && drbg_.seed(entropy,sizeof entropy,domain,sizeof(domain)-1);
    wipe(entropy,sizeof entropy);
    if(!entropy_ready_)drbg_.clear();
    return entropy_ready_;
#else
    mbedtls_ctr_drbg_init(&drbg_);
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_enable();
#endif
    const unsigned char domain[]="OrcDial protocol 4";
    const int result=mbedtls_ctr_drbg_seed(&drbg_,hardware_entropy,nullptr,domain,sizeof(domain)-1);
#if CONFIG_IDF_TARGET_ESP32P4
    bootloader_random_disable();
#endif
    // Reseeding after startup cannot assume P4 SAR is still available. The
    // fresh boot seed supports vastly more output than this accessory uses.
    mbedtls_ctr_drbg_set_reseed_interval(&drbg_,0x7fffffff);
    entropy_ready_=result==0;
    if(!entropy_ready_)mbedtls_ctr_drbg_free(&drbg_);
    return entropy_ready_;
#endif
  }
  bool begin(uint8_t role,const uint8_t mac[6],bool legacy,Transmit transmit,Scan scan=nullptr,Evidence evidence=nullptr) {
    if(task_)return true;
#if CONFIG_IDF_TARGET_ESP32P4
    if(!entropy_ready_)return initialization_failed(Failure::authentication);
#else
    if(!prepare_entropy())return initialization_failed(Failure::authentication); // S3 Wi-Fi is already enabled by Link.
#endif
    role_=role;transmit_=transmit;scan_=scan;evidence_=evidence;std::memcpy(mac_,mac,6);
#if CONFIG_IDF_TARGET_ESP32P4
    // These task-only queues must not fall back into SD/Wi-Fi's internal DMA pool.
    caps_mask_=0;queue_count_=0;
    input_=queue(20,sizeof(Event));actions_=queue(8,sizeof(Event));output_=queue(8,sizeof(Control));
#else
    input_=xQueueCreate(20,sizeof(Event));actions_=xQueueCreate(8,sizeof(Event));output_=xQueueCreate(8,sizeof(Control));
#endif
    if(!input_||!actions_||!output_)return initialization_failed(Failure::transport);
    if(nvs_open("orcdial4",NVS_READWRITE,&store_)!=ESP_OK)return initialization_failed(Failure::storage);
    Trust trust{};uint8_t record[76];size_t n=sizeof record;
    if(nvs_get_blob(store_,"trust",record,&n)==ESP_OK && n==sizeof record && !std::memcmp(record,"ODT4",4) && record[74]<=1 && record[75]<=1) {
      std::memcpy(trust.identity,record+4,16);std::memcpy(trust.peer_identity,record+20,16);
      std::memcpy(trust.peer_mac,record+36,6);std::memcpy(trust.secret,record+42,32);trust.trusted=record[74];trust.boot_connect=record[75];
    } else {
      size_t length=16;
      if(nvs_get_blob(store_,"identity",trust.identity,&length)!=ESP_OK || length!=16) {
        if(random(this,trust.identity,16))return initialization_failed(Failure::authentication);
        if(nvs_set_blob(store_,"identity",trust.identity,16)!=ESP_OK||nvs_commit(store_)!=ESP_OK)return initialization_failed(Failure::storage);
      }
      trust.upgrade=legacy;
    }
    initial_=trust;publish_initial(trust);
#if CONFIG_IDF_TARGET_ESP32P4
    // NVS needs an internal stack; RTC RAM keeps this CPU-only stack out of the DMA pool.
    const auto created=xTaskCreateWithCaps(run,"orcdial_secure",12288,this,1,&task_,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT|MALLOC_CAP_RTCRAM);
#else
    const auto created=xTaskCreate(run,"orcdial_secure",12288,this,1,&task_);
#endif
    if(created!=pdPASS)
      return initialization_failed(Failure::transport);
    return true;
  }
  void enabled(bool on) {enabled_.store(on,std::memory_order_relaxed);}
  // Channel the listener tries first and holds longest (last channel a connection worked on).
  void preferred_channel(uint8_t channel) {preferred_.store(channel,std::memory_order_relaxed);}
  bool receive(const uint8_t* mac,const uint8_t* wire,size_t n) {
    if(!input_||n!=64 || !mac || !wire)return false;
    Event e{};e.kind=0;
    std::memcpy(e.mac,mac,6);std::memcpy(e.data,wire,64);return xQueueSend(input_,&e,0)==pdTRUE;
  }
  bool action(Action a,uint32_t value=0) {if(!actions_)return false;Event e{};e.kind=1;e.action=a;e.value=value;return xQueueSend(actions_,&e,0)==pdTRUE;}
  bool send(const uint8_t* p,size_t n) {
    if(!input_||n>128||!p)return false;
    Event e{};e.kind=2;e.value=generation_.load(std::memory_order_acquire);e.size=uint8_t(n);std::memcpy(e.data,p,n);return xQueueSend(input_,&e,0)==pdTRUE;
  }
  struct Control {uint8_t size=0;uint8_t data[128]{};uint32_t generation=0;};
  bool take(Control& c) {while(output_&&xQueueReceive(output_,&c,0)==pdTRUE)if(c.generation==generation_.load(std::memory_order_acquire))return true;return false;}
  bool observation_ready() const {
    return input_ && actions_ && uxQueueMessagesWaiting(input_) == 0 && uxQueueMessagesWaiting(actions_) == 0;
  }
  uint32_t generation() const { return generation_.load(std::memory_order_acquire); }
  Status status() const {portENTER_CRITICAL(&lock_);Status s=status_;portEXIT_CRITICAL(&lock_);return s;}
  // Smallest amount of the worker's stack that has ever been unused, in bytes (0 before the task exists). Printed by RTL_MEM STATUS so the
  // stack can be sized from a measurement; nothing feeds it back automatically.
  uint32_t stack_free_min() const {return task_?uint32_t(uxTaskGetStackHighWaterMark(task_)):0;}
 private:
#if CONFIG_IDF_TARGET_ESP32P4
  QueueHandle_t queue(UBaseType_t length,UBaseType_t item) {
    QueueHandle_t q=xQueueCreateWithCaps(length,item,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
    if(q){caps_mask_=uint8_t(caps_mask_|(1u<<queue_count_));}
    ++queue_count_;
    return q;
  }
  uint8_t caps_mask_=0,queue_count_=0;   // which of the three queues came from PSRAM (they need vQueueDeleteWithCaps)
  void drop(QueueHandle_t& q,uint8_t index) {
    if(!q)return;
    if(caps_mask_&(1u<<index))vQueueDeleteWithCaps(q);else vQueueDelete(q);
    q=nullptr;
  }
#else
  void drop(QueueHandle_t& q,uint8_t) {if(q){vQueueDelete(q);q=nullptr;}}
#endif
  bool initialization_failed(Failure reason) {
    drop(input_,0);drop(actions_,1);drop(output_,2);
    if(store_){nvs_close(store_);store_=0;}
    task_=nullptr;wipe(&initial_,sizeof initial_);
    portENTER_CRITICAL(&lock_);status_={};status_.state=State::failed;status_.failure=reason;portEXIT_CRITICAL(&lock_);
    return false;
  }
  struct Event {uint8_t kind=0,size=0,mac[6]{},data[128]{};Action action{};uint32_t value=0;};
  static uint32_t now(){return uint32_t(esp_timer_get_time()/1000);}
  static int hardware_entropy(void*,unsigned char* p,size_t n){esp_fill_random(p,n);return 0;}
  static int random(void* context,unsigned char* p,size_t n) {
    auto* r=static_cast<Runtime*>(context);
    if(!r->entropy_ready_)return -1;
#ifdef ORC_SECURE_USE_PSA
    return r->drbg_.generate(p,n)?0:-1;
#else
    return mbedtls_ctr_drbg_random(&r->drbg_,p,n);
#endif
  }
  static bool save(void* ctx,const Trust& t) {
    auto* r=static_cast<Runtime*>(ctx);uint8_t p[76]{};std::memcpy(p,"ODT4",4);std::memcpy(p+4,t.identity,16);
    std::memcpy(p+20,t.peer_identity,16);std::memcpy(p+36,t.peer_mac,6);std::memcpy(p+42,t.secret,32);p[74]=t.trusted;p[75]=t.boot_connect;
    uint8_t check[76];size_t n=sizeof check;
    const bool ok=nvs_set_blob(r->store_,"trust",p,sizeof p)==ESP_OK && nvs_commit(r->store_)==ESP_OK &&
      nvs_get_blob(r->store_,"trust",check,&n)==ESP_OK && n==sizeof p && equal(p,check,n);
    wipe(p,sizeof p);wipe(check,sizeof check);return ok;
  }
  static bool transmit(void* ctx,const uint8_t* mac,const Message& m) {
    auto* r=static_cast<Runtime*>(ctx);uint8_t frame[64];
    for(uint8_t i=0;fragment(m,i,frame);++i) {
      if(!r->enabled_.load(std::memory_order_relaxed)||!r->transmit_(mac,frame))return false;
      vTaskDelay(pdMS_TO_TICKS(8)); // Pace only this worker, never callbacks or UI.
    }return true;
  }
  static void deliver(void* ctx,const uint8_t* p,size_t n) {
    auto* r=static_cast<Runtime*>(ctx);if(n>128)return;Control c{};c.size=uint8_t(n);
    c.generation=r->generation_.load(std::memory_order_relaxed);std::memcpy(c.data,p,n);xQueueSend(r->output_,&c,0);
  }
  void publish_initial(const Trust& t){portENTER_CRITICAL(&lock_);status_={};status_.trusted=t.trusted;status_.boot_connect=t.boot_connect;status_.upgrade=t.upgrade;std::memcpy(status_.identity,t.identity,16);std::memcpy(status_.peer_identity,t.peer_identity,16);portEXIT_CRITICAL(&lock_);}
  static void run(void* ctx) {static_cast<Runtime*>(ctx)->loop();}
  void loop() {
    // Constructor deferred until transport staging permits a fresh boot challenge.
    while(!enabled_.load(std::memory_order_relaxed))vTaskDelay(pdMS_TO_TICKS(20));
    Hooks hooks{this,random,transmit,save,deliver};Session session(role_,mac_,initial_,hooks);
    RetryScheduler retry;
    if(initial_.trusted && initial_.boot_connect){session.connect(false,now());retry.intent(true);}
    wipe(&initial_,sizeof initial_);
    Reassembly assembly;uint8_t assembly_mac[6]{};uint32_t scan_at=0,dwell=ChannelPlanner::kSweepDwellMs;State previous=State::offline;bool was_trusted=session.status().trusted;
    ChannelPlanner planner;LockJudge lock;
    for(;;) {
      const uint32_t time=now();Event e{};
      assembly.expire(time);
      // Network input cannot fill or starve the local Disconnect/Forget queue.
      if(xQueueReceive(actions_,&e,0)==pdTRUE || xQueueReceive(input_,&e,pdMS_TO_TICKS(20))==pdTRUE) {
        if(e.kind==1) {
          // Connect expresses intent to be connected. Boot and Confirm leave the intent as it is; every other
          // action (Pair, Cancel, Disconnect, Forget) clears it so nothing is retried against the user.
          if(e.action!=Action::boot && e.action!=Action::confirm)retry.intent(e.action==Action::connect);
          switch(e.action){case Action::pair:session.pair(time);break;case Action::cancel:session.cancel();break;
            case Action::confirm:session.confirm(e.value,time);break;case Action::connect:session.connect(true,time);break;
            case Action::disconnect:session.disconnect(time);break;case Action::forget:session.forget(time);break;
            case Action::forget_repair:if(session.forget(time))session.pair(time);break;
            case Action::boot:session.boot(e.value!=0);break;}
          assembly.reset();
        }else if(enabled_.load(std::memory_order_relaxed)) {
          if(e.kind==2){if(e.value==generation_.load(std::memory_order_acquire))session.send_control(e.data,e.size,time);}
          else {
            if(!assembly.active())std::memcpy(assembly_mac,e.mac,6);
            if(equal(assembly_mac,e.mac,6)) {Message m{};if(assembly.push(e.data,64,time,m))session.receive(e.mac,m,time);}
          }
        }
      }
      if(enabled_.load(std::memory_order_relaxed))session.tick(time);
      const Status current=session.status();
      if(current.trusted && !was_trusted)retry.intent(true); // pairing just completed: its first connect may also time out
      was_trusted=current.trusted;
      if(current.state!=previous && current.state!=State::connected){generation_.fetch_add(1,std::memory_order_release);xQueueReset(output_);}
      previous=current.state;
      portENTER_CRITICAL(&lock_);status_=current;portEXIT_CRITICAL(&lock_);
      // No retry while the transport is disabled; clear stale fragments so a new attempt starts clean.
      if(enabled_.load(std::memory_order_relaxed) &&
         retry.step(current.state==State::connected,current.state==State::failed && current.failure==Failure::timeout && current.trusted,time)) {
        assembly.reset();session.connect(false,time);
      }
      const bool passive_listen=current.trusted && (current.state==State::offline || current.state==State::paused || current.state==State::failed);
      const bool locked=lock.locked(current.channel_locked,time,evidence_);
      if(scan_ && !locked && (passive_listen || current.state==State::searching || current.state==State::connecting) && uint32_t(time-scan_at)>dwell) {
        planner.preferred(preferred_.load(std::memory_order_relaxed));
        scan_(planner.next(dwell));scan_at=time;
      }
    }
  }
  uint8_t role_=0,mac_[6]{};Transmit transmit_=nullptr;Scan scan_=nullptr;Evidence evidence_=nullptr;Trust initial_{};
  std::atomic<uint8_t> preferred_{0};
  nvs_handle_t store_=0;QueueHandle_t input_=nullptr,actions_=nullptr,output_=nullptr;TaskHandle_t task_=nullptr;
  std::atomic<bool> enabled_{false};std::atomic<uint32_t> generation_{0};
  mutable portMUX_TYPE lock_=portMUX_INITIALIZER_UNLOCKED;Status status_{};
#ifdef ORC_SECURE_USE_PSA
  CtrDrbg drbg_{};bool entropy_ready_=false;
#else
  mbedtls_ctr_drbg_context drbg_{};bool entropy_ready_=false;
#endif
};
} // namespace orc::secure
