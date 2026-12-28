/* Voies materielles pour les notes des jeux N64 : partage entre le SH4 et l'ARM7.

   Le SH4 depose dans une boite aux lettres (en memoire sonore) un bloc par
   morceau de son du jeu (160 echantillons pour Zelda) : la liste des notes
   actives, leur pas de lecture, leur volume et leurs echantillons decodes.
   L'ARM7 range ces echantillons dans un anneau par note et regle, a l'heure
   juste, deux voies de la puce par note (gauche et droite). La puce fait le
   reechantillonnage, le dosage et le melange. */
#ifndef DC_HWVOICES_H
#define DC_HWVOICES_H

#define HV_CTRL      0x21100     /* bloc de controle, en memoire sonore */
#define HV_SLOTS     23
#define HV_RING      8192        /* echantillons par anneau ; deux anneaux par note */
#define HV_FIRST_CH  16          /* voies 16 a 61 */
#define HV_INBOX     65536
#define HV_MAGIC     0x564f4958
#define HV_WRAP      0xffffffff

typedef struct {
	unsigned long head;      /* ecrit par le SH4 */
	unsigned long tail;      /* ecrit par l'ARM */
	unsigned long inbox;     /* adresses en memoire sonore */
	unsigned long rings;
	unsigned long enable;    /* 0 : tout couper et tout oublier */
	unsigned long ack;       /* recopie de enable */
	unsigned long breaks;    /* file videe : les notes en cours doivent repartir de zero */
	unsigned long level;     /* avance de la file, en echantillons a 44100 Hz */
	unsigned long starts, maxerr, blocks, late;
	unsigned long busy;      /* echantillons passes a servir les voix */
	unsigned long lost;      /* une bascule par note : position perdue, la note doit repartir */
	unsigned long reserve[2];
} hv_ctrl_t;

typedef struct {                 /* 32 octets */
	unsigned long size;      /* octets, multiple de 32 ; HV_WRAP : reprendre au debut */
	unsigned long dur;       /* duree en echantillons a 44100 Hz, 24.8 */
	unsigned long nv;
	unsigned long magic;
	unsigned long pad[4];
} hv_block_t;

typedef struct {                 /* 16 octets */
	unsigned long id;        /* note | anneau << 8 | depart << 9 | nombre d'echantillons << 16 */
	unsigned long step;      /* pas de lecture par echantillon a 44100 Hz, 16.16 */
	unsigned long tl;        /* attenuation gauche | droite << 8 */
	unsigned long data;      /* decalage des echantillons dans le bloc | position dans l'anneau << 16 */
} hv_voice_t;

#endif
