#include <linux/module.h>
#include <linux/gpio.h>
#include <linux/interrupt.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/spinlock.h>

#define MANUAL_DEBOUNCE

#define NR_GPIO_LEDS  3
#define ALL_LEDS_OFF  0
#define GPIO_BUTTON   22

/* Module parameters */
static int timer_period_ms = 1000;
module_param(timer_period_ms, int, 0000);
MODULE_PARM_DESC(timer_period_ms, "Period of timer.");

/* LEDs and button GPIOs / IRQ */
static const int led_gpio[NR_GPIO_LEDS] = {25, 27, 4};
static struct gpio_desc *gpio_descriptors[NR_GPIO_LEDS];
static struct gpio_desc *desc_button = NULL;
static int gpio_button_irqn = -1;

/* Timer, sequence state and synchronization */
static struct timer_list my_timer;
static int paused = 0; /* Por defecto no pausado */
static unsigned int cur_count = 0;
static DEFINE_SPINLOCK(lock);

/* Set led state to that specified by mask */
static inline int set_pi_leds(unsigned int mask) {
  int i;
  for (i = 0; i < NR_GPIO_LEDS; i++)
    gpiod_set_value(gpio_descriptors[i], (mask >> (NR_GPIO_LEDS-i-1)) & 0x1 );
  return 0;
}

/* Function invoked when timer expires (fires) */
static void fire_timer(struct timer_list *timer)
{
  unsigned long flags;

  set_pi_leds(cur_count);
  cur_count = (cur_count + 1) % 8;

  spin_lock_irqsave(&lock, flags);
  if (!paused) mod_timer(timer, jiffies + timer_period_ms * HZ / 1000); // Si no está pausado, actualizamos el timer timer_period_ms después
  spin_unlock_irqrestore(&lock, flags);
}

static void my_wq_function(struct work_struct *work)
{
    unsigned long flags;
    int is_paused;

    spin_lock_irqsave(&lock, flags);
    is_paused = paused;
    spin_unlock_irqrestore(&lock, flags);

    if (is_paused)
        del_timer_sync(&my_timer); /* Seguro fuera del spinlock y en contexto de proceso */
    else
        mod_timer(&my_timer, jiffies + timer_period_ms * HZ / 1000);
}

/* Interrupt handler for button **/
static irqreturn_t gpio_irq_handler(int irq, void *dev_id)
{
  struct timer_list *timer;
  unsigned long flags;
#ifdef MANUAL_DEBOUNCE
  static unsigned long last_interrupt = 0;
  unsigned long diff = jiffies - last_interrupt;
  if (diff < 20)
    return IRQ_HANDLED;

  last_interrupt = jiffies;
#endif

  timer = (struct timer_list *)dev_id;

  spin_lock_irqsave(&lock, flags);
  paused = !paused;
  spin_unlock_irqrestore(&lock, flags);
  schedule_work(&my_work);

  return IRQ_HANDLED;
}


static int __init gpioint_init(void)
{
  int i, j;
  int err = 0;
  char gpio_str[10];
  unsigned char gpio_out_ok = 0;
  int timer_ok = 0; // Para controlar si se ha inicializado el timer correctamente

  if(timer_period_ms <= 0) return -EINVAL; // Detectamos si es un timer inválido

  for (i = 0; i < NR_GPIO_LEDS; i++) {
    /* Build string ID */
    sprintf(gpio_str, "led_%d", i);
    //Requesting the GPIO
    if ((err = gpio_request(led_gpio[i], gpio_str))) {
      pr_err("Failed GPIO[%d] %d request\n", i, led_gpio[i]);
      goto err_handle;
    }

    /* Transforming into descriptor **/
    if (!(gpio_descriptors[i] = gpio_to_desc(led_gpio[i]))) {
      pr_err("GPIO[%d] %d is not valid\n", i, led_gpio[i]);
      gpio_free(led_gpio[i]);
      err = -EINVAL;
      goto err_handle;
    }

    gpiod_direction_output(gpio_descriptors[i], 0);
  }


  /* Requesting Button's GPIO */
  if ((err = gpio_request(GPIO_BUTTON, "button"))) {
    pr_err("ERROR: GPIO %d request\n", GPIO_BUTTON);
    goto err_handle;
  }

  /* Configure Button */
  if (!(desc_button = gpio_to_desc(GPIO_BUTTON))) {
    pr_err("GPIO %d is not valid\n", GPIO_BUTTON);
    gpio_free(GPIO_BUTTON);
    err = -EINVAL;
    goto err_handle;
  }

  gpio_out_ok = 1;

  //configure the BUTTON GPIO as input
  gpiod_direction_input(desc_button);

  /*
  ** The lines below are commented because gpiod_set_debounce is not supported
  ** in the Raspberry pi. Debounce is handled manually in this driver.
  */
#ifndef MANUAL_DEBOUNCE
  //Debounce the button with a delay of 200ms
  if (gpiod_set_debounce(desc_button, 200) < 0) {
    pr_err("ERROR: gpio_set_debounce - %d\n", GPIO_BUTTON);
    goto err_handle;
  }
#endif

  // Iniciar timer.
  timer_setup(&my_timer, fire_timer, 0);
  my_timer.expires = jiffies + timer_period_ms*HZ/1000; 
  /* Activate the timer for the first time */
  add_timer(&my_timer);
  timer_ok = 1;

  //Get the IRQ number for our GPIO
  gpio_button_irqn = gpiod_to_irq(desc_button);
  pr_info("IRQ Number = %d\n", gpio_button_irqn);

  if ((err = request_irq(gpio_button_irqn,          // IRQ number
                  gpio_irq_handler,                 // IRQ handler
                  IRQF_TRIGGER_RISING,              // Handler will be called in raising edge
                  "button_leds",                    // used to identify the device name using this IRQ
                  &my_timer))) {                    // device id for shared IRQ
    pr_err("my_device: cannot register IRQ ");
    goto err_handle;
  }


  return 0;
err_handle:
  
  if(timer_ok) del_timer_sync(&my_timer);

  for (j = 0; j < i; j++)
    gpio_free(led_gpio[j]);

  if (gpio_out_ok)
    gpio_free(GPIO_BUTTON);

  return err;
}

static void __exit gpioint_exit(void) {
  int i = 0;

  free_irq(gpio_button_irqn, &my_timer);
  del_timer_sync(&my_timer);
  set_pi_leds(ALL_LEDS_OFF);
  
  for (i = 0; i < NR_GPIO_LEDS; i++)
    gpio_free(led_gpio[i]);

  gpio_free(GPIO_BUTTON);
}

module_init(gpioint_init);
module_exit(gpioint_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Modleds");
