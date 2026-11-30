#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/miscdevice.h>
#include <linux/pwm.h>
#include <linux/workqueue.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/interrupt.h>
#include <linux/gpio.h>

MODULE_LICENSE("GPL");

#define DEVICE_NAME "buzzer" /* Device name */
#define PWM_DEVICE_NAME "pwmchip0"
#define BUFFER_LENGTH 256
#define MANUAL_DEBOUNCE

/** Estructuras de música */
typedef enum {
    BUZZER_STOPPED, /* Buzzer no reproduce nada (la melodía terminó o no ha comenzado) */
    BUZZER_PAUSED,	/* Reproducción pausada por el usuario */
    BUZZER_PLAYING	/* Buzzer reproduce actualmente la melodía */
} buzzer_state_t;

/* Structure to represent a note or rest in a melodic line  */
struct music_step
{
	unsigned int freq : 24; /* Frequency in centihertz */
	unsigned int len : 8;	/* Duration of the note */
};

typedef enum {
    REQUEST_START,		/* Usuario pulsó SW1 durante estado BUZZER_STOPPED */
    REQUEST_RESUME,		/* Usuario pulsó SW1 durante estado BUZZER_PAUSED */
    REQUEST_PAUSE,		/* Usuario pulsó SW1 durante estado BUZZER_PLAYING */
    REQUEST_CONFIG,		/* Usuario está configurando actualmente una nueva melodía vía /dev/buzzer  */
    REQUEST_NONE	    /* Indicador de petición ya gestionada (a establecer por tarea diferida) */
} buzzer_request_t;

/** Variables globales */
int beat = 150; // Valor por defecto del beat
static buzzer_state_t buzzer_state=BUZZER_STOPPED; /* Estado actual de la reproducción */
static buzzer_request_t buzzer_request=REQUEST_NONE;

struct pwm_device *pwm_device = NULL;
struct pwm_state pwm_state;

/* Work descriptor */
struct work_struct my_work;

ssize_t prodcons_write(struct file *filp, const char __user *buf, size_t len, loff_t *off);
ssize_t prodcons_read(struct file *filp, char __user *buf, size_t len, loff_t *off);
int prodcons_open(struct inode *inode, struct file *file);
int prodcons_release(struct inode *inode, struct file *file);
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
    unsigned long flags;
	buzzer_request_t req;
	struct music_step step;
	unsigned int delay_ms;

	if (buzzer_request == REQUEST_CONFIG) {
		return;
	}

	if (buzzer_request == REQUEST_START) {
		buzzer_state = BUZZER_PLAYING;
		buzzer_request = REQUEST_NONE;
		melody_reloaded = false;
		next_note = melody;
	} else if (buzzer_request == REQUEST_RESUME) {
		buzzer_state = BUZZER_PLAYING;
		buzzer_request = REQUEST_NONE;
	} else if (buzzer_request == REQUEST_PAUSE) {
		buzzer_state = BUZZER_PAUSED;
		buzzer_request = REQUEST_NONE;
		pwm_disable(pwm_device);
		return;
	}
}

/** MODULO IRQ */
/* Interrupt handler for button **/
static irqreturn_t gpio_irq_handler(int irq, void *dev_id)
{
#ifdef MANUAL_DEBOUNCE
  static unsigned long last_interrupt = 0;
  unsigned long diff = jiffies - last_interrupt;
  if (diff < 20)
    return IRQ_HANDLED;

  last_interrupt = jiffies;
#endif

  // TODO COnfiguración de la música. Pasar a paused?
  return IRQ_HANDLED;
}


ssize_t prodcons_write(struct file *filp, const char __user *buf, size_t len, loff_t *off)
{
    char* kbuf;               // Buffer en kernel space
    int num;                  // Entero deonde guardaremos el número a procesar
    size_t copy_len;          // Para controlar la copia de datos de buf a kbuf
    
    kbuf = vmalloc(len + 1);
    if (!kbuf)
        return -ENOMEM;

    /* 2. Copiar desde espacio de usuario y cerrar la cadena */
    if (copy_from_user(kbuf, buf, len)) {
        vfree(kbuf);
        return -EFAULT;
    }
    kbuf[len] = '\0';

    if (copy_from_user(kbuf, buf, copy_len)) {
      return -EFAULT; 
    }

    if(sscanf(kbuf, "beat %i", &num) == 1) {
        beat = num;
    } else if (strncmp(kbuf, "music ", 6) == 0) {
        
    } else {
        return -EINVAL;
    }

    return len;
}

ssize_t prodcons_read(struct file *filp, char __user *buf, size_t len, loff_t *off)
{
    char temp[256];
    int nr_bytes;
    int res_snprintf;

    if (*off > 0)
        return 0;

    res_snprintf = snprintf(temp, sizeof(temp), "beat=%i\n", beat);
    if (res_snprintf < 0)
        return -EINVAL;

    nr_bytes = min(res_snprintf, (int)len);
    if (copy_to_user(buf, temp, nr_bytes))
        return -EFAULT;

    *off += nr_bytes;
    return nr_bytes;
}

int modulo_buzzer_init(void)
{
    printk(KERN_INFO "Modulo buzzer cargado\n");

	/* Request utilization of PWM0 device */
	pwm_device = pwm_request(0, PWM_DEVICE_NAME);

	if (IS_ERR(pwm_device))
		return PTR_ERR(pwm_device);

	/* Initialize work structure (with function) */
	INIT_WORK(&my_work, my_wq_function);

	/* Enqueue work */
	schedule_work(&my_work);

    // Comprobamos si falla al crear dev
    if(misc_register(&buzzer_misc)){
        printk(KERN_ERR "[buzzer]Error al crear /dev/buzzer\n");
        return -ENOMEM;
    }

    return 0;
}

void modulo_buzzer_clean(void)
{
	flush_work(&my_work);
    misc_deregister(&buzzer_misc);
    printk(KERN_INFO "Modulo buzzer descargado.\n");
}

module_init(modulo_buzzer_init);
module_exit(modulo_buzzer_clean);