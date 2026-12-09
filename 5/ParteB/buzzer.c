#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/miscdevice.h>
#include <linux/pwm.h>
#include <linux/workqueue.h>
#include <linux/timer.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>
#include <linux/vmalloc.h>
#include <linux/uaccess.h>
#include <linux/spinlock.h>
#include <linux/fs.h>

MODULE_LICENSE("GPL");

#define DEVICE_NAME "buzzer" /* Device name */
#define PWM_DEVICE_NAME "pwmchip0"
#define BUFFER_LENGTH 256
#define MANUAL_DEBOUNCE
#define GPIO_BUTTON 22
#define MAX_NOTES (PAGE_SIZE / sizeof(struct music_step))

struct music_step {
    unsigned int freq : 24;
    unsigned int len : 8;
};

static spinlock_t lock; /* Cerrojo para proteger actualización/consulta de variables buzzer_state y buzzer_request */
static struct music_step* next_note=NULL; /* Puntero a la siguiente nota de la melodía actual  (solo alterado por tarea diferida) */
typedef enum {
    BUZZER_STOPPED, /* Buzzer no reproduce nada (la melodía terminó o no ha comenzado) */
    BUZZER_PAUSED,	/* Reproducción pausada por el usuario */
    BUZZER_PLAYING	/* Buzzer reproduce actualmente la melodía */
} buzzer_state_t;
typedef enum {
    REQUEST_START,		/* Usuario pulsó SW1 durante estado BUZZER_STOPPED */
    REQUEST_RESUME,		/* Usuario pulsó SW1 durante estado BUZZER_PAUSED */
    REQUEST_PAUSE,		/* Usuario pulsó SW1 durante estado BUZZER_PLAYING */
    REQUEST_CONFIG,		/* Usuario está configurando actualmente una nueva melodía vía /dev/buzzer  */
    REQUEST_NONE			/* Indicador de petición ya gestionada (a establecer por tarea diferida) */
} buzzer_request_t;

/** Variables globales */
int beat = 150; // Valor por defecto del beat
static struct music_step *melody = NULL;// Almacenamiento de la melodía
static buzzer_state_t buzzer_state=BUZZER_STOPPED; /* Estado actual de la reproducción */
static buzzer_request_t buzzer_request=REQUEST_NONE;

struct pwm_device *pwm_device = NULL;
struct pwm_state pwm_state;

/* Work descriptor */
struct work_struct my_work;
static bool melody_reloaded = false;

/* Temporizador*/
struct timer_list my_timer;

/*Pulsador SW1 GPIODInterrupt*/
static struct gpio_desc *desc_button = NULL;
static int gpio_button_irqn = -1;

ssize_t prodcons_write(struct file *filp, const char __user *buf, size_t len, loff_t *off);
ssize_t prodcons_read(struct file *filp, char __user *buf, size_t len, loff_t *off);
int modulo_buzzer_init(void);
void modulo_buzzer_clean(void);

static struct file_operations fops = {
    .owner = THIS_MODULE,
    .read = prodcons_read,
    .write = prodcons_write,
};

static struct miscdevice buzzer_misc = {
    .minor = MISC_DYNAMIC_MINOR,
    .name = DEVICE_NAME,
    .mode = 0666,
    .fops = &fops,
};

/** MODULO TEST-BUZZER.C */
/* Transform frequency in centiHZ into period in nanoseconds */
static inline unsigned int freq_to_period_ns(unsigned int frequency)
{
	if (frequency == 0)
		return 0;
	else
		return DIV_ROUND_CLOSEST_ULL(100000000000UL, frequency);
}

/* Check if the current step is and end marker */
static inline int is_end_marker(struct music_step *step)
{
	return (step->freq == 0 && step->len == 0);
}

/**
 *  Transform note length into ms,
 * taking the beat of a quarter note as reference
 */
static inline int calculate_delay_ms(unsigned int note_len, unsigned int qnote_ref)
{
	unsigned char duration = (note_len & 0x7f);
	unsigned char triplet = (note_len & 0x80);
	unsigned char i = 0;
	unsigned char current_duration;
	int total = 0;

	/* Calculate the total duration of the note
	 * as the summation of the figures that make
	 * up this note (bits 0-6)
	 */
	while (duration) {
		current_duration = (duration) & (1 << i);

		if (current_duration) {
			/* Scale note accordingly */
			if (triplet)
				current_duration = (current_duration * 3) / 2;
			/*
			 * 24000/qnote_ref denote number of ms associated
			 * with a whole note (redonda)
			 */
			total += (240000) / (qnote_ref * current_duration);
			/* Clear bit */
			duration &= ~(1 << i);
		}
		i++;
	}
	return total;
}

/** MODULO WQ */
static void my_wq_function(struct work_struct *work)
{
    unsigned long flags; //flags 
	buzzer_request_t req; //request
	struct music_step step; //almacena la nota
	unsigned int delay_ms;  
    unsigned int current_beat; //almacena el beat
    unsigned long expires, ticks, now; //almacena la nota en jiffies y el valor de jiffies
    static unsigned long remaining = 0; //lo que queda de nota, por si se pause en mitad de una reproduccion de una nota

    spin_lock_irqsave(&lock, flags);

    req = buzzer_request;

	if (req == REQUEST_CONFIG) {
        spin_unlock_irqrestore(&lock, flags);
		return;
	} else if (req == REQUEST_START) {
		buzzer_state = BUZZER_PLAYING;
		melody_reloaded = false;
		next_note = melody;
	} else if (req == REQUEST_RESUME) {
		buzzer_state = BUZZER_PLAYING;
        //si cambia la melodia mientras esta en pausa
        if (melody_reloaded) {
            next_note = melody;
            melody_reloaded = false;
            remaining = 0;
        }
	} else if (req == REQUEST_PAUSE) {
		buzzer_state = BUZZER_PAUSED;
	}

    buzzer_request = REQUEST_NONE;

    if (buzzer_state == BUZZER_PAUSED) {
        spin_unlock_irqrestore(&lock, flags);
        expires = my_timer.expires;
        now = jiffies;
        remaining = 0;
        if (del_timer_sync(&my_timer)) {
            if (time_after(expires, now)) {
                remaining = expires - now;

                //Recuperar la nota interrumpida 
                next_note--;
            }
        }
        pwm_disable(pwm_device);
        return;
    }

    // si no estamos reproduciendo - terminar 
    if (buzzer_state != BUZZER_PLAYING) {
        spin_unlock_irqrestore(&lock, flags);
        return;
    }

    //evitar avanzar si hay una nota activa 
    if (req == REQUEST_NONE && timer_pending(&my_timer)) {
        spin_unlock_irqrestore(&lock, flags);
        return;
    }

    // comprobar si ha terminado la melodía 
    if (is_end_marker(next_note)) {
        buzzer_state = BUZZER_STOPPED;
        spin_unlock_irqrestore(&lock, flags);
        pwm_disable(pwm_device);
        return;
    }

    // obtener la siguiente nota 
    step = *next_note; // El struct ocupa 32 bits < 64 bits (tamaño puntero)
    next_note++;
    current_beat = beat;
    spin_unlock_irqrestore(&lock, flags);

    // configurar pwm codigo de testbuzzer
    pwm_init_state(pwm_device, &pwm_state);
    pwm_state.period = freq_to_period_ns(step.freq);
    pwm_disable(pwm_device); // Para los silencios.
    if (pwm_state.period > 0) {

        pwm_set_relative_duty_cycle(&pwm_state, 70, 100);
        pwm_state.enabled = true;

        if (pwm_apply_state(pwm_device, &pwm_state)) {
            spin_lock_irqsave(&lock, flags);
            buzzer_state = BUZZER_STOPPED;
            spin_unlock_irqrestore(&lock, flags);
            remaining = 0;
            return;
        }
    }

    // calcular duracion de la nota 
    if (remaining > 0) {
        ticks = remaining;
        remaining = 0;
    } else {
        delay_ms = calculate_delay_ms(step.len, current_beat);
        ticks = msecs_to_jiffies(delay_ms);
    }

    // programar el temporizador 
    mod_timer(&my_timer, jiffies + max(1UL, ticks));
}

/** MODULO IRQ */
/* Interrupt handler for button **/
static irqreturn_t gpio_irq_handler(int irq, void *dev_id)
{
    unsigned long flags;
#ifdef MANUAL_DEBOUNCE
  static unsigned long last_interrupt = 0;
  unsigned long diff = jiffies - last_interrupt;
  if (diff < 20)
    return IRQ_HANDLED;

  last_interrupt = jiffies;
#endif
    spin_lock_irqsave(&lock, flags);
    //si existe una peticion no la sobreescribimos por eso == a none
    if (buzzer_request == REQUEST_NONE) {
        //en funcion del estado es una request u otra request
        switch (buzzer_state) {
        case BUZZER_STOPPED:
            buzzer_request = REQUEST_START;
            break;
        case BUZZER_PAUSED:
            buzzer_request = REQUEST_RESUME;
            break;
        case BUZZER_PLAYING:
            buzzer_request = REQUEST_PAUSE;
            break;
        }
        schedule_work(&my_work);
    }

    spin_unlock_irqrestore(&lock, flags);
  return IRQ_HANDLED;
}

int parse_melody(const int off, char *melody_str, struct music_step* tmp_melody){
    char* raw = skip_spaces(melody_str+off);
    char* curr_str;
    int count = 0;
    int freq, len;
    char extra;
    struct music_step* curr_note = tmp_melody;

    while((curr_str = strsep(&raw, ",")) != NULL) {
        if(count >= MAX_NOTES - 1) return -ENOSPC;

        if(sscanf(curr_str, "%i:%i %c", &freq, &len, &extra) != 2){
            pr_err("Invalid note format: %s\n", curr_str);
            return -EINVAL;
        }
        
        if(freq < 0 || freq > 0xFFFFFF || len <= 0 || len > 0xFF)
            return -EINVAL;

        curr_note->freq = freq;
        curr_note->len = len;
        curr_note++;

        count++;
    }

    if(count == 0) return -EINVAL;
    curr_note->freq = 0;
    curr_note->len = 0;
    return 0;

}

ssize_t prodcons_write(struct file *filp, const char __user *buf, size_t len, loff_t *off)
{
    char* kbuf;               // Buffer en kernel space
    int num, err;             // Entero deonde guardaremos el número a procesar y err
    unsigned long flags;
    struct music_step* tmp_melody = NULL, *aux = NULL;
    
    if((*off) > 0) return len;

    kbuf = vmalloc(len + 1);
    if (!kbuf)
        return -ENOMEM;

    /* 2. Copiar desde espacio de usuario y cerrar la cadena */
    if (copy_from_user(kbuf, buf, len)) {
        err = -EFAULT;
        goto err_kbuf;
    }
    kbuf[len] = '\0';

    if(sscanf(kbuf, "beat %i", &num) == 1) {
        if(num < 1) {
            err = -EINVAL;
            goto err_kbuf;
        }
        spin_lock_irqsave(&lock, flags);
        beat = num;
        spin_unlock_irqrestore(&lock, flags);
    } else if (strncmp(kbuf, "music ", 6) == 0) {
        // Procesar la música
        spin_lock_irqsave(&lock, flags);

        if(buzzer_state == BUZZER_PLAYING || buzzer_request != REQUEST_NONE) {
            spin_unlock_irqrestore(&lock, flags);
            err = -EBUSY;
            goto err_kbuf;
        } else {
            buzzer_request = REQUEST_CONFIG;
            spin_unlock_irqrestore(&lock, flags);
        }

        tmp_melody = vmalloc(PAGE_SIZE);
        if (!tmp_melody){
            err = -ENOMEM;
            goto err_config;
        }

        if((err = parse_melody(6, kbuf, tmp_melody)) < 0) {
            goto err_tmp;
        } else {
            spin_lock_irqsave(&lock, flags);
            aux = melody;
            melody = tmp_melody;
            melody_reloaded = true;
            next_note = melody;
            buzzer_request = REQUEST_NONE;
            spin_unlock_irqrestore(&lock, flags);
            vfree(aux);
        }
    } else {
        err = -EINVAL;
        goto err_kbuf;
    }
    vfree(kbuf);
    return len;

err_tmp:
    vfree(tmp_melody);
err_config:
    spin_lock_irqsave(&lock, flags);
    buzzer_request = REQUEST_NONE;
    spin_unlock_irqrestore(&lock, flags);
err_kbuf:
    vfree(kbuf);
    return err;
}

ssize_t prodcons_read(struct file *filp, char __user *buf, size_t len, loff_t *off)
{
    char temp[256];
    int nr_bytes;
    int current_beat;
    unsigned long flags;
    int res_snprintf;

    //spinlock para el beat
    spin_lock_irqsave(&lock, flags);
    current_beat = beat;
    spin_unlock_irqrestore(&lock, flags);

    if (*off > 0)
        return 0;

    res_snprintf = snprintf(temp, sizeof(temp), "beat=%i\n", current_beat);
    if (res_snprintf < 0)
        return -EINVAL;

    nr_bytes = min(res_snprintf, (int)len);
    if (copy_to_user(buf, temp, nr_bytes))
        return -EFAULT;

    *off += nr_bytes;
    return nr_bytes;
}

/* timer sacado de example_timer*/
static void fire_timer(struct timer_list *timer)
{
    unsigned long flags;
    spin_lock_irqsave(&lock, flags);
    //si esta sonando y no hay otra tarea planifica la tarea 
    if (buzzer_state == BUZZER_PLAYING && buzzer_request == REQUEST_NONE) {
        schedule_work(&my_work);
    }

    spin_unlock_irqrestore(&lock, flags);
}

int modulo_buzzer_init(void)
{
    int err, gpio_out_ok = 1;
    // reservo memoria para la melodia
    melody = vmalloc(PAGE_SIZE);
    if (!melody) return -ENOMEM;

    melody[0].freq = 0;
    melody[0].len = 0;

    //inicializo el spinlock y dem as recursos
    spin_lock_init(&lock);
    INIT_WORK(&my_work, my_wq_function);
    timer_setup(&my_timer, fire_timer, 0);

    //pwm
    pwm_device = pwm_request(0, PWM_DEVICE_NAME);
    if (IS_ERR(pwm_device)) {
        err = PTR_ERR(pwm_device);
        goto error_melody;
    }

    //pulsador
    if ((err = gpio_request(GPIO_BUTTON, "button"))) {
        pr_err("ERROR: GPIO %d request\n", GPIO_BUTTON);
        goto error_pwm;
    }

    /* Configure Button */
    if (!(desc_button = gpio_to_desc(GPIO_BUTTON))) {
        pr_err("GPIO %d is not valid\n", GPIO_BUTTON);
        gpio_free(GPIO_BUTTON);
        err = -EINVAL;
        goto error_pwm;
    }

    gpio_out_ok = 1;

    gpio_button_irqn = gpio_to_irq(GPIO_BUTTON);
    if (gpio_button_irqn < 0) {
        err = gpio_button_irqn;
        goto error_gpio;
    }

    //configure the BUTTON GPIO as input
    gpiod_direction_input(desc_button);

    // /dev/buzzer
    if ((err = misc_register(&buzzer_misc)))
        goto error_gpio;

    //registrar interrupcion 
    if ((err = request_irq(gpio_button_irqn, gpio_irq_handler, IRQF_TRIGGER_RISING, "buzzer", NULL))) goto error_misc;
    printk(KERN_INFO "Modulo buzzer cargado\n");
    return 0;
//hago labels para todos lo posibles errores ya que hay que hacer free de todos
error_misc:
    misc_deregister(&buzzer_misc);
error_gpio:
    if(gpio_out_ok) gpio_free(GPIO_BUTTON);
error_pwm:
    pwm_free(pwm_device);
error_melody:
    vfree(melody);

    return err;
}

void modulo_buzzer_clean(void)
{
    unsigned long flags;

    misc_deregister(&buzzer_misc);
    //quito las interrupciones
    free_irq(gpio_button_irqn, NULL);
    //impedir nuevas planificaciones desde timer
    spin_lock_irqsave(&lock, flags);
    
    buzzer_request = REQUEST_CONFIG;

    spin_unlock_irqrestore(&lock, flags);
    //cancelar work pendiente
    cancel_work_sync(&my_work);
    //elimino el timer
    del_timer_sync(&my_timer);
    //libero pwm
    pwm_disable(pwm_device);
    pwm_free(pwm_device);
    //libero gpio
    gpio_free(GPIO_BUTTON);
    //libero la memoria de la melodia
    vfree(melody);

    printk(KERN_INFO "Modulo buzzer descargado.\n");
}

module_init(modulo_buzzer_init);
module_exit(modulo_buzzer_clean);