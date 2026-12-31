#include <zephyr/app_version.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>

LOG_MODULE_REGISTER(ek_ra8p1_lan, LOG_LEVEL_INF);

#define TRIAL_TIMEOUT_MS (120 * MSEC_PER_SEC)

int main(void)
{
	const int64_t trial_deadline = k_uptime_get() + TRIAL_TIMEOUT_MS;

	while (true) {
		const bool confirmed = boot_is_img_confirmed();

		LOG_INF("Firmware %s (%s)", APP_VERSION_STRING,
			confirmed ? "confirmed" : "awaiting confirmation");

		if (!confirmed && k_uptime_get() >= trial_deadline) {
			LOG_WRN("Update was not confirmed; restarting to roll back");
			k_sleep(K_MSEC(250));
			sys_reboot(SYS_REBOOT_COLD);
		}

		k_sleep(K_SECONDS(5));
	}
}
