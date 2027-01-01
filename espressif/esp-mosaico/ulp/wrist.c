#include "ulp_lp_core_gpio.h"
#include "ulp_lp_core_utils.h"

/* BMI270 keeps its interrupt asserted until the main processor reads the
 * status. A short pulse on this shared line can be discarded locally. */
int main(void)
{
    ulp_lp_core_gpio_clear_intr_status();
    ulp_lp_core_delay_us(8000);
    if (!ulp_lp_core_gpio_get_level(LP_IO_NUM_2))
    {
        ulp_lp_core_wakeup_main_processor();
    }
    return 0;
}
