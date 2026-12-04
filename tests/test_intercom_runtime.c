#include "intercom_runtime.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    ic_page_t page = {0};
    ic_page_start(&page, UINT32_MAX - 1000);
    assert(page.active && page.position == 0);
    assert(!ic_page_advance(&page, 998));
    page.position = IC_PAGE_TONE_SAMPLES;
    assert(!ic_page_advance(&page, 998));
    assert(ic_page_advance(&page, 999));
    assert(page.position == 0 && page.next_ms == 2999);
    page.position = IC_PAGE_TONE_SAMPLES;
    assert(!ic_page_advance(&page, 2998));
    assert(ic_page_advance(&page, 2999));
    ic_page_stop(&page);
    assert(!page.active && !ic_page_advance(&page, 10000));
    int16_t tone[320]; size_t position=0;
    assert(ic_page_tone_fill(tone,320,&position)==320 && position==320);
    assert(tone[1]>0 && tone[100]!=0);
    while(position<2000) assert(ic_page_tone_fill(tone,320,&position)==320);
    assert(position==2240);
    for(unsigned i=80;i<320;i++) assert(tone[i]==0);
    while(position<IC_PAGE_TONE_SAMPLES)
        assert(ic_page_tone_fill(tone,320,&position)==320);
    assert(position==IC_PAGE_TONE_SAMPLES);
    assert(ic_page_tone_fill(tone,320,&position)==0);
    ic_wifi_policy_t p={0};int rssi[8]={-30,-60,-128,-128,-128,-128,-128,-128};
    assert(ic_wifi_choose(&p,rssi,2,100)==0);
    ic_wifi_failed(&p,0,100);assert(ic_wifi_choose(&p,rssi,2,101)==1);
    assert(ic_wifi_choose(&p,rssi,2,10000)==1);
    ic_wifi_failed(&p,1,101);assert(ic_wifi_choose(&p,rssi,2,102)==-1);
    assert(ic_wifi_choose(&p,rssi,2,2100)==0);
    ic_wifi_failed(&p,0,2100);assert(p.retry_at[0]==6100);
    ic_wifi_succeeded(&p,0);assert(ic_wifi_choose(&p,rssi,2,2200)==0);
    ic_wifi_succeeded(&p,1);ic_wifi_failed(&p,0,UINT32_MAX-100);assert(ic_wifi_choose(&p,rssi,2,10)==1);
    rssi[1]=-128;assert(ic_wifi_choose(&p,rssi,2,2000)==0);
    assert(ic_wifi_ap_should_enable(false,false,false,0,0));
    assert(!ic_wifi_ap_should_enable(false,true,false,29999,0));
    assert(ic_wifi_ap_should_enable(false,true,false,30000,0));
    assert(ic_wifi_ap_should_enable(false,true,false,5,UINT32_MAX-30000));
    assert(ic_wifi_ap_should_enable(false,true,true,100,0));
    assert(!ic_wifi_ap_should_enable(true,true,true,100,0));
    assert(!ic_boot_healthy(4999,0,4999,4999,true));
    assert(ic_boot_healthy(5000,0,5000,5000,true));
    assert(!ic_boot_healthy(6001,0,5000,6001,true));
    assert(!ic_boot_healthy(6001,0,6001,5000,true));
    assert(!ic_boot_healthy(5000,0,5000,5000,false));
    assert(ic_boot_healthy(6000,UINT32_MAX-10,6000,6000,true));
    puts("Paging tone envelope, Wi-Fi fallback/backoff/wrap and OTA local health policy: PASS");return 0;
}

