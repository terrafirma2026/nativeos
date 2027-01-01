// Locally administered address shared by synthetic packet fixtures.
static UINT8 rx[2048],tx[1536];
static void test_nic(void){
    const UINT8 sample[]={2,0,0,0,0,7};
    cp(mac,sample,6);
}
