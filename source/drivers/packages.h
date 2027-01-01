// Store verifies and commits receipts first. Boot, install and removal
// all publish driver package state through this same operation.
static void driver_packages_sync(void){
    unsigned length;
    const uint8_t *p=store_payload(STORE_AUDIO,&length);
    ha_profile_set(p,length);
    HaFilter next={0};
    if(store_ready(STORE_FILTER)){
        p=store_payload(STORE_FILTER,&length);
        ha_filter_decode(&next,p,length);
    }
    ha_filter=next;
}
