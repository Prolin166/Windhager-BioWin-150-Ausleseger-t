
#include <WiFi.h>
#include <WiFiUdp.h>
#include <LON.h>

#include <HA.h>
#include <Macros.h>

const char *udpAddress = "255.255.255.255"; /* Broadcast ins eigene Netz (vorher fest 192.168.1.255) */
const int udpPort = 3333;
const int udpPortIn = 3334;

WiFiUDP lon_udp_out;
WiFiUDP lon_udp_in;

extern float tempsens_value;

volatile uint32_t lon_rx_activity = 0;
bool lon_udp_begun = false;

struct tm timeStruct;

uint32_t manual_set_temperature = 80;
bool manual_set_active = false;
uint32_t manual_set_next = 0;
uint32_t manual_set_end = 0;
uint32_t manual_set_duration = 1800;

volatile lonStat_t lon_stat;

extern bool time_valid;
extern volatile bool lon_rx_running;
uint8_t lon_buffer[LON_BUFFER_LEN];
uint32_t lon_buffer_pos = 0;
uint32_t lon_bit_duration = 0;
uint32_t lon_last_error = 0;

bool lon_save = false;

volatile lonPacket_t lon_rx_packets[LON_PACKET_COUNT];

static void handle_req_item(const nv_handle_item_t *item, const uint8_t *payload, uint8_t length)
{
    char mqtt_topic[64];
    char message[16];
    float result = 0;
    bool is_float = false;

    /* we know the buffer is bigger, as there is a checksum, so this will work - but not clean */
    uint16_t raw16 = ((uint16_t)payload[0] << 8) | payload[1];
    uint16_t raw8 = payload[0];

    switch (item->type)
    {
    case SNVT_DISP:
        sprintf(message, "%c%c %d", payload[0], payload[1], payload[3]);
        mqtt_publish_string("feeds/string/%s/display", message);
        result = raw8 - 0x30;
        break;

    case SNVT_count:
        if (raw16 == 0xFFFF)
        {
            raw16 = 0;
        }
        result = raw16;
        break;
        
    case MES_counter:
        if (raw16 == 0xFFFF)
        {
            return;
        }
        result = raw16;
        break;

    case SNVT_rpm:
    case SNVT_time_hour:
        result = raw16;
        break;

    case SNVT_mass_kilo:
        result = raw16 / 10.0f;
        break;

    case MES_raw100:
        if (raw16 == 0x7FFF || raw16 == 0x8000)
        {
            return;
        }
        result = (int16_t)raw16 / 100.0f;
        is_float = true;
        break;

    case MES_pellet_10kg:
        if (raw16 == 0xFFFF)
        {
            return;
        }
        result = raw16 * 10.0f; /* Rohwert in 10 kg -> kg */
        break;

    case SNVT_temp:
    {
        if (raw16 == 0x7FFF)
        {
            return;
        }
        result = (raw16 / 10.0f) - 273.15f;
        is_float = true;
        break;
    }

    case SNVT_temp_p:
    {
        if (raw16 == 0x7FFF || raw16 == 0x8000) /* nur "kein Wert" verwerfen, negative Temperaturen behalten */
        {
            return;
        }
        result = (int16_t)raw16 / 100.0f;
        is_float = true;
        break;
    }

    case SNVT_lev_percent:
        result = (int16_t)raw16 / 200.0f;
        is_float = true;
        break;

    case SNVT_lev_cont:
        result = raw8 / 2.0f;
        is_float = true;
        break;

    default:
        return;
    }

    if (item->destination)
    {
        *item->destination = result;
    }

    if (is_float)
    {
        strcpy(mqtt_topic, "feeds/float/%s/");
        strcat(mqtt_topic, item->name);
        mqtt_publish_float(mqtt_topic, result);
    }
    else
    {
        strcpy(mqtt_topic, "feeds/integer/%s/");
        strcat(mqtt_topic, item->name);
        mqtt_publish_int(mqtt_topic, (int)result);
    }
}

static void register_req_item(const nv_handle_item_t *item)
{
    char mqtt_topic[64];
    bool is_float = false;

    t_ha_entity entity;

    memset(&entity, 0x00, sizeof(entity));

    switch (item->type)
    {
    case SNVT_DISP:
        break;
    case SNVT_temp_p:
    case SNVT_temp:
        entity.dev_class = "temperature";
        entity.unit_of_meas = "°C";
        entity.state_class = "measurement"; /* damit HA Langzeitstatistik fuehrt */
        is_float = true;
        break;
    case SNVT_rpm:
        entity.unit_of_meas = "rpm";
        entity.state_class = "measurement";
        break;
    case SNVT_mass_kilo:
        entity.dev_class = "weight";
        entity.unit_of_meas = "kg";
        break;
    case MES_raw100:
        entity.state_class = "measurement";
        entity.ent_cat = "diagnostic";
        is_float = true;
        break;
    case MES_pellet_10kg:
        entity.dev_class = "weight";
        entity.unit_of_meas = "kg";
        entity.state_class = "total_increasing";
        break;
    case SNVT_lev_percent:
    case SNVT_lev_cont:
        entity.unit_of_meas = "%";
        entity.state_class = "measurement";
        is_float = true;
        break;
    case SNVT_time_hour:
        entity.unit_of_meas = "h";
        entity.state_class = "total_increasing";
        break;
    case MES_counter:
        entity.state_class = "total_increasing";
        break;
    case SNVT_count:
        break;

    default:
        return;
    }

    entity.id = item->name;
    entity.name = item->description;
    entity.type = ha_sensor;

    if (is_float)
    {
        strcpy(mqtt_topic, "feeds/float/%s/");
        strcat(mqtt_topic, item->name);
    }
    else
    {
        strcpy(mqtt_topic, "feeds/integer/%s/");
        strcat(mqtt_topic, item->name);
    }
    entity.stat_t = strdup(mqtt_topic);
    if (!ha_add(&entity))
    {
        free((void *)entity.stat_t);
    }
}

static const nv_sel_item_t nv_sel_items[] = {
    {0x000, {SNVT_temp_p, NULL, "temp-aussen", "Temperatur Aussen"}}, /* bestaetigt: FB -0,1 bei Bus -0,19 (Display schneidet ab) */
    {0x010, {SNVT_temp_p, NULL, "temp-vorlauf-soll-hk", "Kessel-Anforderung Heizkreis"}},
    {0x012, {SNVT_temp_p, NULL, "temp-vorlauf-soll-ww", "Kessel-Anforderung Warmwasser"}}, /* 90 °C bei WW-Ladung, Kessel begrenzt auf Max 72 */
    {0x072, {SNVT_temp_p, NULL, "temp-soll-ww", "Temperatur Warmwasser soll"}},
    {0x101, {SNVT_count, NULL, "fehlercode", "Fehlercode"}}}; /* 0x110 vom FA entfernt: kam nur selten, Kessel-Ist jetzt per Abfrage 60/0x24 */

/* Broadcasts, die je nach Absender etwas anderes bedeuten (Stand 29.11.2026) */
typedef struct
{
    uint8_t src;
    uint16_t sel;
    nv_handle_item_t handle;
} nv_selsrc_item_t;

static const nv_selsrc_item_t nv_selsrc_items[] = {
    {45, 0x110, {SNVT_temp_p, NULL, "temp-puffer-unten", "Temperatur Puffer unten (BUL-Fühler)"}}}; /* bestaetigt: FB 5210 "Kessel" 37,1 = Puffer unten */

static const nv_req_item_t nv_req_items[] = {
    /* Feuerungsautomat (Adresse 60): Zuordnung von g3gg0 passt bei diesem aelteren BioWIN nicht
       (z. B. Betriebsstunden 4112 statt ~41.300, Zustand 207) -> ersetzt durch eigene, per Scan ermittelte Zuordnung (siehe unten) */

    /* UML C1 (Adresse 10) - alle Werte am FB 5210/InfoWIN bestaetigt (30.11.2026); 0x1D entfernt (immer 0) */
    {10, 0x1B, {SNVT_temp_p, NULL, "temp-speicher", "Temperatur Warmwasser"}}, /* bestaetigt: FB 5210 54,6 */
    {10, 0x1E, {SNVT_lev_cont, NULL, "ww-ladeventil", "Warmwasser-Ladung"}},
    {10, 0x24, {SNVT_lev_cont, NULL, "fbh-pumpe", "Heizkreispumpe"}},
    {10, 0x23, {SNVT_temp_p, NULL, "temp-vorlauf-ist", "Temperatur Vorlauf"}},                    /* bestaetigt: FB 5210 Vorlauf 45,6 */
    {10, 0x22, {SNVT_temp_p, NULL, "temp-vorlauf-soll", "Temperatur Vorlauf soll"}},  /* = Anforderung - 20 K */
    {10, 0x25, {SNVT_lev_percent, NULL, "hk-mischer", "Mischer Heizkreis (Stellsignal)"}}, /* bei WW-Vorrang -100 */
    {10, 0x2C, {SNVT_temp_p, NULL, "temp-raum", "Temperatur Raum (Bedienmodul)"}}, /* bestaetigt: FB 5210 24,6 */

    /* Feuerungsautomat (60) - per Scan bestaetigt 29.11.2026 */
    {60, 0x23, {SNVT_temp_p, NULL, "temp-kessel-soll", "Temperatur Kessel soll"}}, /* = InfoWIN Kessel-Soll 72 */
    {60, 0x1B, {SNVT_time_hour, NULL, "betriebsstunden", "Betriebsstunden"}},                      /* Rohwert 41391 = InfoWIN */
    {60, 0x12, {MES_pellet_10kg, NULL, "pellets-gesamt", "Pelletverbrauch gesamt"}}, /* Rohwert 5260 x 10 kg = 52,6 t */
    {60, 0x24, {SNVT_temp_p, NULL, "temp-kessel", "Temperatur Kessel"}},                           /* bestaetigt: 59,03 = InfoWIN 59 */
    {60, 0x27, {SNVT_temp, NULL, "temp-abgas", "Temperatur Abgas"}}, /* bestaetigt: 105,1/99,6 bei InfoWIN ~100-107/97 */

    /* Kesselleistung: Byte/2 = %, 200 = 100 % (29.11. Brennen voll), 175 = 87,5 % (30.11. moduliert) */
    {60, 0x15, {SNVT_lev_cont, NULL, "leistung", "Kesselleistung"}},

    /* Brennerstarts: 0x7F32 = 32562 = InfoWIN Serviceebene "Anzahl der Brennerstarts" (30.11.) */
    {60, 0x1C, {MES_counter, NULL, "brennerstarts", "Brennerstarts"}},

    /* 0x20/0x22: Thermocontrol-Fuehler (Brennraum)  in Kelvin/10 (Ruhe ~31 C, 37 % ~307 C, 100 % ~537 C,
       steigt in der Zuendphase, faellt nach Brennerende in ~20 min) - am InfoWIN nicht anzeigbar */
    {60, 0x20, {SNVT_temp, NULL, "fa-0x20", "Brennraumtemperatur (Thermocontrol)"}},
    {60, 0x22, {SNVT_temp, NULL, "fa-0x22", "Brennraumtemperatur gefiltert (Thermocontrol)"}}}; /* FA 0x25 entfernt: stand immer auf 0 */

uint16_t crc16_table[] = {
    0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5,
    0x60C6, 0x70E7, 0x8108, 0x9129, 0xA14A, 0xB16B,
    0xC18C, 0xD1AD, 0xE1CE, 0xF1EF, 0x1231, 0x0210,
    0x3273, 0x2252, 0x52B5, 0x4294, 0x72F7, 0x62D6,
    0x9339, 0x8318, 0xB37B, 0xA35A, 0xD3BD, 0xC39C,
    0xF3FF, 0xE3DE, 0x2462, 0x3443, 0x0420, 0x1401,
    0x64E6, 0x74C7, 0x44A4, 0x5485, 0xA56A, 0xB54B,
    0x8528, 0x9509, 0xE5EE, 0xF5CF, 0xC5AC, 0xD58D,
    0x3653, 0x2672, 0x1611, 0x0630, 0x76D7, 0x66F6,
    0x5695, 0x46B4, 0xB75B, 0xA77A, 0x9719, 0x8738,
    0xF7DF, 0xE7FE, 0xD79D, 0xC7BC, 0x48C4, 0x58E5,
    0x6886, 0x78A7, 0x0840, 0x1861, 0x2802, 0x3823,
    0xC9CC, 0xD9ED, 0xE98E, 0xF9AF, 0x8948, 0x9969,
    0xA90A, 0xB92B, 0x5AF5, 0x4AD4, 0x7AB7, 0x6A96,
    0x1A71, 0x0A50, 0x3A33, 0x2A12, 0xDBFD, 0xCBDC,
    0xFBBF, 0xEB9E, 0x9B79, 0x8B58, 0xBB3B, 0xAB1A,
    0x6CA6, 0x7C87, 0x4CE4, 0x5CC5, 0x2C22, 0x3C03,
    0x0C60, 0x1C41, 0xEDAE, 0xFD8F, 0xCDEC, 0xDDCD,
    0xAD2A, 0xBD0B, 0x8D68, 0x9D49, 0x7E97, 0x6EB6,
    0x5ED5, 0x4EF4, 0x3E13, 0x2E32, 0x1E51, 0x0E70,
    0xFF9F, 0xEFBE, 0xDFDD, 0xCFFC, 0xBF1B, 0xAF3A,
    0x9F59, 0x8F78, 0x9188, 0x81A9, 0xB1CA, 0xA1EB,
    0xD10C, 0xC12D, 0xF14E, 0xE16F, 0x1080, 0x00A1,
    0x30C2, 0x20E3, 0x5004, 0x4025, 0x7046, 0x6067,
    0x83B9, 0x9398, 0xA3FB, 0xB3DA, 0xC33D, 0xD31C,
    0xE37F, 0xF35E, 0x02B1, 0x1290, 0x22F3, 0x32D2,
    0x4235, 0x5214, 0x6277, 0x7256, 0xB5EA, 0xA5CB,
    0x95A8, 0x8589, 0xF56E, 0xE54F, 0xD52C, 0xC50D,
    0x34E2, 0x24C3, 0x14A0, 0x0481, 0x7466, 0x6447,
    0x5424, 0x4405, 0xA7DB, 0xB7FA, 0x8799, 0x97B8,
    0xE75F, 0xF77E, 0xC71D, 0xD73C, 0x26D3, 0x36F2,
    0x0691, 0x16B0, 0x6657, 0x7676, 0x4615, 0x5634,
    0xD94C, 0xC96D, 0xF90E, 0xE92F, 0x99C8, 0x89E9,
    0xB98A, 0xA9AB, 0x5844, 0x4865, 0x7806, 0x6827,
    0x18C0, 0x08E1, 0x3882, 0x28A3, 0xCB7D, 0xDB5C,
    0xEB3F, 0xFB1E, 0x8BF9, 0x9BD8, 0xABBB, 0xBB9A,
    0x4A75, 0x5A54, 0x6A37, 0x7A16, 0x0AF1, 0x1AD0,
    0x2AB3, 0x3A92, 0xFD2E, 0xED0F, 0xDD6C, 0xCD4D,
    0xBDAA, 0xAD8B, 0x9DE8, 0x8DC9, 0x7C26, 0x6C07,
    0x5C64, 0x4C45, 0x3CA2, 0x2C83, 0x1CE0, 0x0CC1,
    0xEF1F, 0xFF3E, 0xCF5D, 0xDF7C, 0xAF9B, 0xBFBA,
    0x8FD9, 0x9FF8, 0x6E17, 0x7E36, 0x4E55, 0x5E74,
    0x2E93, 0x3EB2, 0x0ED1, 0x1EF0};

uint16_t crc16(const uint8_t *data_p, uint8_t length)
{
    uint16_t crc = 0xFFFF;

    for (int pos = 0; pos < length; pos++)
    {
        crc = crc16_table[((crc >> 8) ^ data_p[pos]) & 0xFF] ^ (crc << 8);
    }

    return crc ^ 0xFFFF;
}

void lon_queue_packet()
{
    uint16_t bitCount = lon_buffer_pos + 1;
    uint8_t byteCount = min(bitCount / 8, LON_BUFFER_LEN);

    lon_buffer_pos = 0;

    if (byteCount == 0)
    {
        // Serial.printf("lon_queue_packet: empty\n");
        return;
    }

    for (uint32_t pos = 0; pos < LON_PACKET_COUNT; pos++)
    {
        if (!lon_rx_packets[pos].filled)
        {
            for (uint32_t bytePos = 0; bytePos < byteCount; bytePos++)
            {
                lon_rx_packets[pos].payload[bytePos] = lon_buffer[bytePos];
            }

            lon_rx_packets[pos].errorCode = lon_last_error;
            lon_rx_packets[pos].bitCount = bitCount;
            lon_rx_packets[pos].bitDuration = lon_bit_duration;
            lon_rx_packets[pos].filled = 1;

            lon_stat.rx_count++;

            // Serial.printf("lon_queue_packet: queued at %d\n", pos);
            return;
        }
    }
}

/* ---- Fehleranalyse: die letzten fehlerhaften Telegramme merken ---- */
lonCrcFail_t lon_crc_fail[LON_CRC_FAIL_MAX];
uint32_t lon_crc_fail_pos = 0;
uint32_t lon_err_count[8];

static void crc_fail_store(volatile lonPacket_t *p, uint8_t pkt_len)
{
    lonCrcFail_t *e = &lon_crc_fail[lon_crc_fail_pos % LON_CRC_FAIL_MAX];
    lon_crc_fail_pos++;
    e->valid = 1;
    e->errorCode = p->errorCode;
    e->bitCount = p->bitCount;
    e->bitDuration = p->bitDuration;
    e->len = pkt_len > sizeof(e->data) ? sizeof(e->data) : pkt_len;
    for (int i = 0; i < e->len; i++)
    {
        e->data[i] = p->payload[i];
    }
    e->lastMs = millis();
    lon_err_count[p->errorCode & 7]++;
}

/* ---- Scan-Modus ---- */
bool lon_scan_mode = false;            /* true: alle NV-Nummern reihum abfragen (nur lesend) */
static const uint8_t lon_scan_dests[] = {60}; /* UML (10) ist zugeordnet, Modul 11 gibt es nicht -> nur noch Feuerungsautomat scannen */
lonScanNv_t lon_scan_nv[LON_SCAN_NV_MAX];
lonScanSel_t lon_scan_sel[LON_SCAN_SEL_MAX];
uint32_t lon_src_seen[128];

/* Temperatur-Kandidaten als eigene Roh-Sensoren an HA melden (max. 30) */
static int lon_raw_entities = 0;

static void scan_publish(const char *kind, uint8_t src, uint16_t num, const uint8_t *d, int len)
{
    /* Roh-Sensoren nicht mehr an HA melden (Aufraeumen 29.11.2026). Rohwerte stehen weiter auf /scan. */
    return;
    if (len != 2)
    {
        return;
    }
    uint16_t u = ((uint16_t)d[0] << 8) | d[1];
    if (u == 0x7FFF || u == 0x8000 || u == 0xFFFF || u == 0)
    {
        return;
    }
    float v = (int16_t)u / 100.0f;
    if (v < -40.0f || v > 150.0f)
    {
        return;
    }

    char id[32];
    char topic[64];
    snprintf(id, sizeof(id), "%s-%d-%x", kind, src, num);
    snprintf(topic, sizeof(topic), "feeds/float/%%s/%s", id);

    if (!ha_exists(id))
    {
        if (lon_raw_entities >= 30)
        {
            return;
        }
        char name[40];
        snprintf(name, sizeof(name), "Roh %s %d/0x%X", kind, src, num);

        t_ha_entity entity;
        memset(&entity, 0x00, sizeof(entity));
        entity.id = strdup(id);
        entity.name = strdup(name);
        entity.dev_class = "temperature";
        entity.unit_of_meas = "°""C";
        entity.state_class = "measurement";
        entity.type = ha_sensor;
        entity.stat_t = strdup(topic);

        if (!ha_add(&entity))
        {
            free((void *)entity.id);
            free((void *)entity.name);
            free((void *)entity.stat_t);
            return;
        }
        lon_raw_entities++;
    }
    mqtt_publish_float(topic, v);
}

static void scan_store_nv(uint8_t src, uint8_t idx, const uint8_t *d, int len)
{
    scan_publish("nv", src, idx, d, len);
    if (len < 0) len = 0;
    if (len > 8) len = 8;
    int slot = -1;
    for (int i = 0; i < LON_SCAN_NV_MAX; i++)
    {
        if (lon_scan_nv[i].valid && lon_scan_nv[i].src == src && lon_scan_nv[i].idx == idx) { slot = i; break; }
        if (slot < 0 && !lon_scan_nv[i].valid) slot = i;
    }
    if (slot < 0) return;
    lonScanNv_t *e = &lon_scan_nv[slot];
    e->valid = 1; e->src = src; e->idx = idx; e->len = len;
    memcpy(e->data, d, len);
    e->count++; e->lastMs = millis();
}

static void scan_store_sel(uint8_t src, uint16_t sel, const uint8_t *d, int len)
{
    scan_publish("sel", src, sel, d, len);
    if (len < 0) len = 0;
    if (len > 8) len = 8;
    int slot = -1;
    for (int i = 0; i < LON_SCAN_SEL_MAX; i++)
    {
        if (lon_scan_sel[i].valid && lon_scan_sel[i].src == src && lon_scan_sel[i].sel == sel) { slot = i; break; }
        if (slot < 0 && !lon_scan_sel[i].valid) slot = i;
    }
    if (slot < 0) return;
    lonScanSel_t *e = &lon_scan_sel[slot];
    e->valid = 1; e->src = src; e->sel = sel; e->len = len;
    memcpy(e->data, d, len);
    e->count++; e->lastMs = millis();
}

void lon_parse(const uint8_t *payload, uint8_t length)
{
    uint8_t pos = 0;

    pos++;
    uint8_t npdu_pduFormat = (payload[pos] >> 4) & 3;
    uint8_t npdu_addFormat = (payload[pos] >> 2) & 3;
    uint8_t npdu_domainLength = (payload[pos] >> 0) & 3;
    uint8_t npdu_src = 0;

    uint8_t npdu_domainLengths[] = {0, 8, 24, 48};
    uint8_t npdu_addLengths[] = {24, 24, 32, 72};

    pos++;
    npdu_src = payload[pos + 1] & 0x7F;
    if (npdu_addFormat == 2 && ((payload[pos + 1] & 0x80) == 0))
    {
        /* this is type 2b */
        pos += 2;
    }
    pos += npdu_addLengths[npdu_addFormat] / 8;
    pos += npdu_domainLengths[npdu_domainLength] / 8;

    lon_src_seen[npdu_src & 0x7F]++;

    /* only handle PDUFmt APDU */
    switch (npdu_pduFormat)
    {
    /* APDU */
    case 1:
    {
        uint16_t spduType = (payload[pos] >> 4) & 0x07;
        pos++;

        switch (spduType)
        {
        case 0x02:
        {
            uint8_t apduType = payload[pos] >> 5;
            uint8_t apduCommand = payload[pos] & 0x1F;

            pos++;

            /* NM/ND response */
            if (apduType == 1)
            {
                /* Network variable fetch */
                if (apduCommand == 0x13)
                {
                    uint8_t nvIndex = payload[pos];
                    pos++;

                    scan_store_nv(npdu_src, nvIndex, &payload[pos], (int)length - pos - 2);

                    for (int idx = 0; idx < COUNT(nv_req_items); idx++)
                    {
                        if (nv_req_items[idx].dest == npdu_src &&
                            nv_req_items[idx].nvar == nvIndex)
                        {
                            handle_req_item(&nv_req_items[idx].handle, &payload[pos], length - pos);
                        }
                    }
                }
            }
            break;
        }
        }
        break; /* fehlte im Original: NV-Antworten liefen sonst in die Broadcast-Auswertung */
    }

    /* APDU */
    case 3:
    {
        uint16_t destinType = (payload[pos] << 8) | payload[pos + 1];

        if ((destinType & 0xC000) != 0x8000 || pos >= length)
        {
            return;
        }
        uint16_t sel = destinType & 0x3FFF;

        pos += 2;
        scan_store_sel(npdu_src, sel, &payload[pos], (int)length - pos - 2);
        for (int idx = 0; idx < COUNT(nv_sel_items); idx++)
        {
            if (sel == 0x110 && npdu_src != 60)
            {
                continue; /* 0x110 vom BUL ist der Pufferfuehler, nicht der Kessel */
            }
            if (nv_sel_items[idx].sel == sel)
            {
                handle_req_item(&nv_sel_items[idx].handle, &payload[pos], length - pos);
            }
        }
        for (int idx = 0; idx < COUNT(nv_selsrc_items); idx++)
        {
            if (nv_selsrc_items[idx].sel == sel && nv_selsrc_items[idx].src == npdu_src)
            {
                handle_req_item(&nv_selsrc_items[idx].handle, &payload[pos], length - pos);
            }
        }

        break;
    }
    }
}

void lon_disable()
{
    digitalWrite(LON_TX, LOW);
    digitalWrite(LON_TX_EN, LOW);

    lon_rx_disable();
}

uint32_t lon_tx_blocked = 0;

/* Sendesperre: nur NV-Leseanfragen (Network Variable Fetch) duerfen auf den Bus */
static bool lon_is_read_request(const uint8_t *d, uint32_t len)
{
    return len == 10 && d[0] == 0x01 && d[1] == 0x19 && d[2] == 0x01 && d[3] == 0xFF && d[4] == 0x01 &&
           (d[5] & 0x80) && d[6] == 0x54 && d[7] == 0x0D && d[8] == 0x73;
}

void lon_write(uint8_t *data, uint32_t length)
{
    uint8_t buffer[100];

    if (!lon_is_read_request(data, length))
    {
        lon_tx_blocked++;
        Serial.printf("[LON] Sendeversuch gesperrt (%u)\n", lon_tx_blocked);
        return;
    }

    if (length > sizeof(buffer) - 4)
    {
        return;
    }

    memcpy(&buffer[2], data, length);

    uint16_t crc = crc16(&buffer[2], length);
    uint16_t txSize = length + 4;

    buffer[0] = 0xFF;
    buffer[1] = 0xFE;
    buffer[txSize - 2] = crc >> 8;
    buffer[txSize - 1] = crc;

    lon_tx(buffer, txSize);
}

void lon_statTime()
{
    if (!lon_stat.stat_start_valid && time_valid)
    {
        getTime((struct tm *)&lon_stat.stat_start);
        lon_stat.stat_start_valid = 1;
    }
}

void lon_initStat()
{
    File file = SPIFFS.open("/lonstate.bin", "r");
    if (!file)
    {
        Serial.println("[E] failed to open file for reading");
    }
    else
    {
        file.read((uint8_t *)&lon_stat, sizeof(lon_stat));
        file.close();
        Serial.println("[i] read status from SPIFFS");
    }

    if (lon_stat.magic1 != 0xDEADBEEF || lon_stat.magic2 != 0x55AA55AA || lon_stat.version != LONSTATE_VERSION)
    {
        Serial.println("[i] incorrect magics or version, reinit status");

        memset((void *)&lon_stat, 0x00, sizeof(lonStat_t));

        lon_stat.magic1 = 0xDEADBEEF;
        lon_stat.magic2 = 0x55AA55AA;
        lon_stat.error = 0;
        lon_stat.version = LONSTATE_VERSION;

        lon_stat.foerder_soll = 0;
    }

    lon_stat.stat_start_valid = 0;
    lon_statTime();

    lon_stat.burning_minutes = 0;
    lon_stat.last_error_minutes = 0x7FFFFFFF;
    lon_stat.rx_count = 0;
    lon_stat.crc_errors = 0;
    lon_stat.min_len_0 = 0xFFFFFFFF;
    lon_stat.avg_len_0 = 0;
    lon_stat.max_len_0 = 0;
    lon_stat.min_len_1 = 0xFFFFFFFF;
    lon_stat.avg_len_1 = 0;
    lon_stat.max_len_1 = 0;
}

void lon_setup()
{
    for (int pos = 0; pos < COUNT(nv_req_items); pos++)
    {
        register_req_item(&nv_req_items[pos].handle);
    }
    for (int pos = 0; pos < COUNT(nv_sel_items); pos++)
    {
        register_req_item(&nv_sel_items[pos].handle);
    }
    for (int pos = 0; pos < COUNT(nv_selsrc_items); pos++)
    {
        register_req_item(&nv_selsrc_items[pos].handle);
    }
    lon_initStat();

    pinMode(LON_RX, INPUT);
    pinMode(LON_TX, OUTPUT);
    pinMode(LON_TX_EN, OUTPUT);

    digitalWrite(LON_TX, LOW);
    digitalWrite(LON_TX_EN, LOW);

    lon_tx_setup();
    lon_rx_setup();
}

/* ---- Antworten des Feuerungsautomaten (Adresse 60) retten ----
   Der Feuerungsautomat antwortet so schnell auf unsere Abfrage, dass der Empfaenger
   seinen Telegrammkopf verpasst und erst mitten im Telegramm (1 Bit versetzt) synchronisiert.
   Uebrig bleibt: "54 2D 33 <NV-Nr> <Daten...> <CRC>" (eine NV-Fetch-Antwort).
   Der CRC-Zwischenstand nach dem verlorenen Kopf ist konstant 0x72DD (aus 13 Telegrammen
   verschiedener Laenge ermittelt). Damit laesst sich die Antwort sicher pruefen. */
uint32_t lon_fa_recovered = 0;

static uint16_t crc16_from(uint16_t crc, const uint8_t *data_p, uint8_t length)
{
    for (int pos = 0; pos < length; pos++)
    {
        crc = crc16_table[((crc >> 8) ^ data_p[pos]) & 0xFF] ^ (crc << 8);
    }
    return crc ^ 0xFFFF;
}

static bool lon_recover_fa(const uint8_t *in, uint16_t bitCount)
{
    uint8_t stored = bitCount / 8;
    uint8_t out[48];

    if (stored < 6 || stored > sizeof(out) - 4) /* 6: Antworten mit nur 1 Datenbyte (55 Bit) zulassen */
    {
        return false;
    }

    /* um 1 Bit nach rechts schieben (fehlendes fuehrendes 0-Bit ergaenzen) */
    memset(out, 0, sizeof(out));
    for (int i = 0; i <= stored; i++)
    {
        uint8_t hi = (i > 0) ? (uint8_t)(in[i - 1] << 7) : 0;
        uint8_t lo = (i < stored) ? (uint8_t)(in[i] >> 1) : 0;
        out[i] = hi | lo;
    }

    if (out[0] != 0x54 || out[1] != 0x2D || out[2] != 0x33)
    {
        return false;
    }

    uint16_t total = bitCount + 1;
    if (total < 16 + 5 * 8)
    {
        return false;
    }
    uint8_t plen = (total - 16) / 8; /* 54 2D 33 NV Daten... */
    if (plen + 1 > stored)
    {
        return false;
    }

    /* CRC-Zwischenstand nach dem verlorenen Kopf haengt vom Absender ab:
       0x72DD = Feuerungsautomat (60), 0x05D8 = UML C1 (10) - beide aus echten Telegrammen ermittelt */
    static const uint16_t states[] = {0x72DD, 0x05D8};
    static const uint8_t srcs[] = {60, 10};
    int found = -1;
    for (int s = 0; s < 2; s++)
    {
        uint16_t crc = crc16_from(states[s], out, plen);
        /* erstes CRC-Byte voll, vom zweiten das oberste Bit pruefen */
        if (out[plen] == (crc >> 8) && !((out[plen + 1] ^ (uint8_t)crc) & 0x80))
        {
            found = s;
            break;
        }
    }
    if (found < 0)
    {
        return false;
    }
    uint8_t src = srcs[found];

    uint8_t nvIndex = out[3];
    uint8_t dlen = plen - 4;

    lon_fa_recovered++;
    lon_src_seen[src]++;
    scan_store_nv(src, nvIndex, &out[4], dlen);

    for (int idx = 0; idx < COUNT(nv_req_items); idx++)
    {
        if (nv_req_items[idx].dest == src && nv_req_items[idx].nvar == nvIndex)
        {
            handle_req_item(&nv_req_items[idx].handle, &out[4], dlen + 2);
        }
    }
    return true;
}

bool lon_loop()
{
    int curTime = millis();
    static int nextTime = 0;
    uint8_t type = 0;
    static int nextTimeSend = 1000;
    static int nextTimeSave = 1000;
    static int nvVarPos = 0;
    bool hasWork = false;

    if (WiFi.status() != WL_CONNECTED)
    {
        lon_udp_begun = false;
    }

    if (nextTimeSave <= curTime)
    {
        File file = SPIFFS.open("/lonstate.bin", "w");
        if (!file)
        {
            Serial.println("[E] failed to open file for writing");
        }
        else
        {
            file.write((const uint8_t *)&lon_stat, sizeof(lon_stat));
            file.close();
            Serial.println("[i] cyclic status save");
        }
        nextTimeSave = curTime + 10 * 60 * 1000;
    }

    if (manual_set_active)
    {
        if (curTime >= manual_set_next)
        {
            manual_set_next = curTime + 5000;
            uint8_t manual_cmd[] = "\x00\x35\x01\xFF\x02\x54\x80\x12\x22\x60";
            uint16_t temp = manual_set_temperature * 100;

            manual_cmd[8] = temp >> 8;
            manual_cmd[9] = temp & 0xFF;

            lon_write(manual_cmd, 10);
        }

        if (curTime >= manual_set_end)
        {
            manual_set_active = false;
            manual_set_next = 0;
            manual_set_end = 0;
        }
    }

    if (nextTimeSend <= curTime || lon_save)
    {
        uint8_t nvVarCommand[] = "\x01\x19\x01\xFF\x01\x80\x54\x0D\x73\x00";

        static uint8_t scanDest = 0;
        static uint8_t scanIdx = 0;
        uint32_t interval = 2500; /* Abfrage alle 2,5 s statt 0,5 s */

        static bool scanTurn = false;
        scanTurn = !scanTurn;

        /* im Scan-Modus abwechselnd: Scan-Abfrage an den Feuerungsautomaten / normale Werteliste (UML) */
        if (lon_scan_mode && scanTurn)
        {
            nvVarCommand[5] |= lon_scan_dests[scanDest];
            nvVarCommand[9] = scanIdx;
            scanIdx++;
            if (scanIdx >= 0x40)
            {
                scanIdx = 0;
                scanDest = (scanDest + 1) % COUNT(lon_scan_dests);
            }
            interval = 2500; /* 1 s fuehrte zu ~13 % CRC-Fehlern */
        }
        else
        {
            nvVarCommand[5] |= nv_req_items[nvVarPos].dest;
            nvVarCommand[9] = nv_req_items[nvVarPos].nvar;
            nvVarPos = (nvVarPos + 1) % COUNT(nv_req_items);
        }

        /* request NV variables */
        lon_write(nvVarCommand, 10);

        nextTimeSend = curTime + interval;
        hasWork = true;
        lon_save = false;
    }
    else if (WiFi.status() == WL_CONNECTED)
    {
        if (!lon_udp_begun)
        {
            lon_udp_in.begin(udpPortIn);
            lon_udp_begun = true;
        }

        uint32_t received = lon_udp_in.parsePacket();

        if (received > 0)
        {
            uint8_t buffer[100];

            lon_udp_in.read(buffer, sizeof(buffer));
            /* UDP-Eingang deaktiviert: keine Telegramme aus dem Netzwerk auf den Bus */

            hasWork = true;
        }
    }

    /* initalize statistics start time ASAP */
    lon_statTime();

    /* reset 24-statistics about ignition times */
    getTime(&timeStruct);

    /* count burning minutes */
    static uint32_t lastMinute = 61;
    if (lastMinute != timeStruct.tm_min)
    {
        lastMinute = timeStruct.tm_min;
        if (lon_stat.pmx_state == 5 || lon_stat.pmx_state == 8)
        {
            lon_stat.burning_minutes++;
        }
    }

    uint32_t igniteStatPos = (timeStruct.tm_hour * 12) + (timeStruct.tm_min / 5);
    if (lon_stat.igniteStatPos != igniteStatPos)
    {
        lon_stat.igniteStatPos = igniteStatPos;
        lon_stat.igniteStats[lon_stat.igniteStatPos] = 0;
    }

    lon_rx_loop();

    if (nextTime <= curTime)
    {
        /* not threadsafe. but.. who cares... */
        lon_stat.ignites_24h = 0;
        for (int slot = 0; slot < 24 * 12; slot++)
        {
            lon_stat.ignites_24h += lon_stat.igniteStats[slot];
        }

        if (WiFi.status() == WL_CONNECTED)
        {
            type = 1;
            lon_udp_out.beginPacket(udpAddress, udpPort);
            lon_udp_out.write((const uint8_t *)&type, 1);
            lon_udp_out.write((const uint8_t *)&lon_stat.min_len_0, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.avg_len_0, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.max_len_0, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.min_len_1, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.avg_len_1, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.max_len_1, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.rx_count, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.crc_errors, 4);
            uint32_t val = ESP.getFreeHeap();
            lon_udp_out.write((const uint8_t *)&val, 4);
            val = ESP.getHeapSize();
            lon_udp_out.write((const uint8_t *)&val, 4);
            val = ESP.getFreePsram();
            lon_udp_out.write((const uint8_t *)&val, 4);
            val = ESP.getPsramSize();
            lon_udp_out.write((const uint8_t *)&val, 4);

            struct tm timeStruct;
            getStartupTime(&timeStruct);
            lon_udp_out.write((const uint8_t *)&timeStruct, sizeof(struct tm));
            lon_udp_out.write((const uint8_t *)&lon_stat.stat_start, sizeof(struct tm));

            lon_udp_out.write((const uint8_t *)&lon_stat.ignites_24h, 4);
            lon_udp_out.write((const uint8_t *)&lon_stat.igniteStats, sizeof(lon_stat.igniteStats));

            uint32_t temp = tempsens_value * 100;
            lon_udp_out.write((const uint8_t *)&temp, 4);

            lon_udp_out.endPacket();
        }
        nextTime = curTime + 10000;
    }

    for (int pos = 0; pos < LON_PACKET_COUNT; pos++)
    {
        if (lon_rx_packets[pos].filled)
        {
            const uint8_t *pkt_data = (const uint8_t *)lon_rx_packets[pos].payload;
            uint8_t pkt_len = (uint8_t)(lon_rx_packets[pos].bitCount / 8);

            led_set(0, 0, 255, 0);

            uint16_t crcCalc = crc16(pkt_data, pkt_len - 2);
            uint16_t crcPkt = (((uint16_t)pkt_data[pkt_len - 2] << 8) | pkt_data[pkt_len - 1]);

            if (crcCalc != crcPkt && lon_recover_fa(pkt_data, lon_rx_packets[pos].bitCount))
            {
                /* versetzte Antwort des Feuerungsautomaten gerettet und ausgewertet */
            }
            else if (crcCalc != crcPkt)
            {
                lon_stat.crc_errors++;
                if (lon_rx_packets[pos].errorCode == 0)
                {
                    lon_rx_packets[pos].errorCode = 6;
                }
                crc_fail_store(&lon_rx_packets[pos], pkt_len);
            }
            else
            {
                lon_parse(pkt_data, pkt_len);
            }

            type = 2;

            if (WiFi.status() == WL_CONNECTED)
            {
                lon_udp_out.beginPacket(udpAddress, udpPort);
                lon_udp_out.write((const uint8_t *)&type, 1);
                lon_udp_out.write((const uint8_t *)&lon_rx_packets[pos].errorCode, 1);
                lon_udp_out.write((const uint8_t *)&lon_rx_packets[pos].bitCount, 2);
                lon_udp_out.write((const uint8_t *)&lon_rx_packets[pos].bitDuration, 2);
                lon_udp_out.write(pkt_data, pkt_len);
                lon_udp_out.endPacket();
            }

            /*
                  Serial.printf("Received packet: (%d byte) ", pkt_len);
                  for(int pos = 0; pos < pkt_len; pos++)
                  {
                    Serial.printf(" %02X", pkt_data[pos]);
                  }
                  Serial.printf("\n");
            */

            lon_rx_packets[pos].filled = 0;
            led_set(0, 0, 0, 0);

            hasWork = true;
        }
    }

    return hasWork;
}
