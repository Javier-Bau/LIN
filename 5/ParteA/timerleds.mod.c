#include <linux/module.h>
#include <linux/export-internal.h>
#include <linux/compiler.h>

MODULE_INFO(name, KBUILD_MODNAME);

__visible struct module __this_module
__section(".gnu.linkonce.this_module") = {
	.name = KBUILD_MODNAME,
	.init = init_module,
#ifdef CONFIG_MODULE_UNLOAD
	.exit = cleanup_module,
#endif
	.arch = MODULE_ARCH_INIT,
};



static const struct modversion_info ____versions[]
__used __section("__versions") = {
	{ 0x5e2a1eed, "gpiod_direction_output" },
	{ 0x340187c5, "gpiod_direction_input" },
	{ 0x02f9bbf0, "init_timer_key" },
	{ 0x058c185a, "jiffies" },
	{ 0xa470b7e2, "add_timer" },
	{ 0x02ed30de, "gpiod_to_irq" },
	{ 0xe8213e80, "_printk" },
	{ 0x9126ce86, "request_threaded_irq" },
	{ 0xd272d446, "__x86_return_thunk" },
	{ 0x2352b148, "timer_delete_sync" },
	{ 0xbbdf8f4e, "gpiod_put" },
	{ 0x90a48d82, "__ubsan_handle_out_of_bounds" },
	{ 0xd272d446, "__stack_chk_fail" },
	{ 0xe1e1f979, "_raw_spin_lock_irqsave" },
	{ 0x32feeafc, "mod_timer" },
	{ 0x81a1a811, "_raw_spin_unlock_irqrestore" },
	{ 0x2352b148, "timer_delete" },
	{ 0xf96fd5f9, "gpiod_set_value" },
	{ 0x9dd4105e, "free_irq" },
	{ 0xc2614bbe, "param_ops_int" },
	{ 0xd272d446, "__fentry__" },
	{ 0xdd6830c7, "sprintf" },
	{ 0x76a97ac1, "gpio_request" },
	{ 0x1e84811c, "gpio_to_desc" },
	{ 0xba157484, "module_layout" },
};

static const u32 ____version_ext_crcs[]
__used __section("__version_ext_crcs") = {
	0x5e2a1eed,
	0x340187c5,
	0x02f9bbf0,
	0x058c185a,
	0xa470b7e2,
	0x02ed30de,
	0xe8213e80,
	0x9126ce86,
	0xd272d446,
	0x2352b148,
	0xbbdf8f4e,
	0x90a48d82,
	0xd272d446,
	0xe1e1f979,
	0x32feeafc,
	0x81a1a811,
	0x2352b148,
	0xf96fd5f9,
	0x9dd4105e,
	0xc2614bbe,
	0xd272d446,
	0xdd6830c7,
	0x76a97ac1,
	0x1e84811c,
	0xba157484,
};
static const char ____version_ext_names[]
__used __section("__version_ext_names") =
	"gpiod_direction_output\0"
	"gpiod_direction_input\0"
	"init_timer_key\0"
	"jiffies\0"
	"add_timer\0"
	"gpiod_to_irq\0"
	"_printk\0"
	"request_threaded_irq\0"
	"__x86_return_thunk\0"
	"timer_delete_sync\0"
	"gpiod_put\0"
	"__ubsan_handle_out_of_bounds\0"
	"__stack_chk_fail\0"
	"_raw_spin_lock_irqsave\0"
	"mod_timer\0"
	"_raw_spin_unlock_irqrestore\0"
	"timer_delete\0"
	"gpiod_set_value\0"
	"free_irq\0"
	"param_ops_int\0"
	"__fentry__\0"
	"sprintf\0"
	"gpio_request\0"
	"gpio_to_desc\0"
	"module_layout\0"
;

MODULE_INFO(depends, "");


MODULE_INFO(srcversion, "0D9F10C8C7DA909331EACA3");
