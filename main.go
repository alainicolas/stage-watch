// Improlex : régie d'un spectacle d'impro, envoie des messages courts aux montres des improvisateurs.
// Un seul exécutable : hub WebSocket + pages /admin (Régie), /public, /sim, /install (installation USB des montres).
package main

import (
	"bytes"
	"embed"
	"encoding/json"
	"flag"
	"fmt"
	"io"
	"io/fs"
	"log"
	"net"
	"net/http"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"sort"
	"strconv"
	"strings"
	"sync"
	"time"

	"github.com/gorilla/websocket"
)

//go:embed web
var webFS embed.FS

// Version d'Improlex (l'app). Le firmware des montres a sa propre version (FW_VERSION dans firmware/src/config.h).
const appVersion = "1.0.0"

const (
	maxText      = 120 // garde-fou ; la vraie limite est l'écran 12 x 8 (vérifiée par l'admin)
	pongWait     = 30 * time.Second
	pingInterval = 10 * time.Second
	writeWait    = 5 * time.Second
	maxWatches   = 14
)

// ---------- Modèle ----------

type Message struct {
	MsgID int64  `json:"msgId"`
	To    int    `json:"to"`
	Text  string `json:"text"`
	Time  int64  `json:"time"` // ms epoch
	Acked bool   `json:"acked"`
	AckAt int64  `json:"ackAt,omitempty"`
	// Pending : retenu côté serveur jusqu'à la fin de l'animation public (mode révélation)
	Pending bool `json:"pending,omitempty"`
	// Émoticône : clé de l'image (Text = son nom) ; Missing : la montre ne l'a pas, elle n'a rien affiché
	Emo     string `json:"emo,omitempty"`
	Missing bool   `json:"missing,omitempty"`
}

type Watch struct {
	ID         int    `json:"id"`
	Name       string `json:"name"`
	Online     bool   `json:"online"`
	Battery    int    `json:"battery"` // -1 inconnu
	MilliV     int    `json:"mv"`      // tension batterie (mV), 0 = inconnue
	USB        bool   `json:"usb"`     // câble branché
	Charging   bool   `json:"chg"`     // en charge
	FW         string `json:"fw"`      // version du firmware
	lastBatLog int64
	LastSeen   int64     `json:"lastSeen"`
	Last       *Message  `json:"last"`
	Sim        bool      `json:"sim"`
	Photo      string    `json:"photo"`
	WiFi       []string  `json:"wifi,omitempty"`     // noms des 3 réseaux mémorisés
	Slot       int       `json:"slot"`               // réseau utilisé (0..2), -1 inconnu
	RSSI       int       `json:"rssi"`               // signal Wi-Fi (dBm)
	Lum        int       `json:"lum"`                // luminosité (%)
	OTA        string    `json:"ota,omitempty"`      // état de la mise à jour en cours
	Musician   bool      `json:"musician"`           // musicien : toujours à droite (Régie et page public)
	Emo        *watchEmo `json:"emo,omitempty"`      // émoticônes dans la montre (nil : firmware sans émoticônes)
	Conflict   bool      `json:"conflict,omitempty"` // deux montres annoncent ce numéro
	Net        string    `json:"net,omitempty"`      // test d'un réseau ou passage sur un autre : en cours ou résultat
	conn       *client
	mac        string   // adresse de la montre connectée (firmware 0.4.2 et plus)
	replacedAt int64    // dernière connexion remplacée par une autre (firmware sans adresse)
	flapAt     int64    // deux remplacements rapprochés : sans doute deux montres avec ce numéro
	emoCap     bool     // firmware avec émoticônes (0.4.0 et plus)
	emoBase    []string // clés présentes dans les emplacements de base / imports (retour de la montre)
	emoImp     []string
	emoSync    string // téléchargement en cours
	emoErr     string
	netCap     bool   // firmware qui sait tester un réseau et passer sur un autre (0.5.0 et plus)
	netJob     string // "wifi-test" / "wifi-use" en cours ("" : rien)
	netSlot    int
	netAt      int64
}

type Config struct {
	Names  map[string]string `json:"names"`
	Photos map[string]int64  `json:"photos"` // id -> version (anti-cache)
	// Animation de la page public à chaque envoi
	Animate *bool `json:"animate"`
	// Révélation : la montre reçoit le message seulement quand il « atterrit » sur la page public
	Reveal bool `json:"reveal"`
	// Réseaux écrits dans les montres par l'installation USB (mots de passe : seulement sur ce laptop)
	InstallWiFi []WiFiNet `json:"installWifi,omitempty"`
	// Composition : montres affichées (1..Count) et montres des musiciens (toujours à droite)
	Count     int   `json:"count,omitempty"`
	Musicians []int `json:"musicians,omitempty"`
	Musician  int   `json:"musician,omitempty"` // ancien format (un seul musicien), repris au chargement
	// Raccourcis clavier de la Régie (1–9, 10–14, 0) pour choisir les montres ; nil = activés
	Shortcuts *bool `json:"shortcuts,omitempty"`
	// Page public : titre en haut (vide = aucun) et marges (% de l'écran, pour les TV qui rognent les bords)
	PublicTitle  string  `json:"publicTitle,omitempty"`
	PublicMargin int     `json:"publicMargin,omitempty"`
	Auth         AuthCfg `json:"auth"`
	// Bouton « Émoticônes » à côté du message dans la Régie ; nil = activé
	Emoticones *bool `json:"emoticones,omitempty"`
}

const defaultCount = 8

func (h *Hub) isMusician(id int) bool {
	for _, m := range h.cfg.Musicians {
		if m == id {
			return true
		}
	}
	return false
}

func (h *Hub) setMusician(id int, on bool) {
	list := []int{}
	for _, m := range h.cfg.Musicians {
		if m != id {
			list = append(list, m)
		}
	}
	if on {
		list = append(list, id)
		sort.Ints(list)
	}
	h.cfg.Musicians = list
	if w, ok := h.watches[id]; ok {
		w.Musician = on
	}
}

func (h *Hub) shortcuts() bool { return h.cfg.Shortcuts == nil || *h.cfg.Shortcuts }

// Nombre de montres affichées (Régie et page public)
func (h *Hub) count() int {
	if h.cfg.Count < 1 || h.cfg.Count > maxWatches {
		return defaultCount
	}
	return h.cfg.Count
}

type client struct {
	conn *websocket.Conn
	send chan []byte
	role string
	id   int
}

type Hub struct {
	mu         sync.Mutex
	watches    map[int]*Watch
	viewers    map[*client]bool // admin + public
	refused    map[*client]int  // montres refusées : leur numéro est déjà pris par une autre montre
	installers map[*client]bool // pages /install ouvertes (installation USB active)
	inst       *installer
	history    []Message
	nextID     int64
	// fin prévue de la dernière animation public planifiée (ms epoch)
	animBusyUntil int64
	cfg           Config
	cfgPath       string
	dataDir       string
	logFile       *os.File
	emo           *emoLib
}

func newHub(dataDir string) *Hub {
	h := &Hub{watches: map[int]*Watch{}, viewers: map[*client]bool{}, refused: map[*client]int{}, installers: map[*client]bool{}, nextID: time.Now().UnixMilli()}
	h.cfgPath = filepath.Join(dataDir, "improlex-config.json")
	// Ancien nom (StageWatch) : on reprend les réglages
	if old := filepath.Join(dataDir, "stagewatch-config.json"); fileExists(old) && !fileExists(h.cfgPath) {
		_ = os.Rename(old, h.cfgPath)
	}
	h.dataDir = dataDir
	h.cfg = Config{Names: map[string]string{}, Photos: map[string]int64{}}
	if b, err := os.ReadFile(h.cfgPath); err == nil {
		if err := json.Unmarshal(b, &h.cfg); err != nil {
			// le fichier va être réécrit : on en garde une copie, rien n'est perdu
			log.Printf("ATTENTION : %s illisible (%v) — noms et photos par défaut ; copie gardée : %s", h.cfgPath, err, keepUnreadable(h.cfgPath, b))
		}
		if h.cfg.Names == nil {
			h.cfg.Names = map[string]string{}
		}
		if h.cfg.Photos == nil {
			h.cfg.Photos = map[string]int64{}
		}
	}
	h.ensureAuth()
	h.emo = loadEmoLib(dataDir)
	if h.cfg.Musician > 0 && len(h.cfg.Musicians) == 0 { // ancien format
		h.cfg.Musicians, h.cfg.Musician = []int{h.cfg.Musician}, 0
	}
	for i := 1; i <= maxWatches; i++ {
		h.watches[i] = &Watch{ID: i, Name: h.nameOf(i), Battery: -1, Photo: h.photoOf(i), Musician: h.isMusician(i)}
	}
	_ = os.MkdirAll(filepath.Join(dataDir, "logs"), 0o755)
	lp := filepath.Join(dataDir, "logs", "show-"+time.Now().Format("2006-01-02")+".log")
	if f, err := os.OpenFile(lp, os.O_CREATE|os.O_APPEND|os.O_WRONLY, 0o644); err == nil {
		h.logFile = f
	}
	return h
}

func (h *Hub) nameOf(id int) string {
	if n, ok := h.cfg.Names[strconv.Itoa(id)]; ok && n != "" {
		return n
	}
	return fmt.Sprintf("Participant %d", id)
}

func (h *Hub) photoOf(id int) string {
	if v, ok := h.cfg.Photos[strconv.Itoa(id)]; ok {
		return fmt.Sprintf("/photo/%d?v=%d", id, v)
	}
	return ""
}

func (h *Hub) photoPath(id int) string {
	return filepath.Join(h.dataDir, "photos", strconv.Itoa(id)+".img")
}

// POST (corps = image, déjà réduite par l'admin) ou DELETE
func (h *Hub) servePhotoAPI(w http.ResponseWriter, r *http.Request) {
	id, err := strconv.Atoi(r.URL.Query().Get("id"))
	if err != nil || id < 1 || id > maxWatches {
		http.Error(w, "id invalide", 400)
		return
	}
	switch r.Method {
	case http.MethodPost:
		b, err := io.ReadAll(io.LimitReader(r.Body, 5<<20))
		if err != nil || len(b) == 0 {
			http.Error(w, "image invalide", 400)
			return
		}
		if !isImage(b) {
			http.Error(w, "format non supporté", 400)
			return
		}
		_ = os.MkdirAll(filepath.Join(h.dataDir, "photos"), 0o755)
		if err := writeAtomic(h.photoPath(id), b); err != nil {
			http.Error(w, err.Error(), 500)
			return
		}
		h.mu.Lock()
		h.cfg.Photos[strconv.Itoa(id)] = time.Now().UnixMilli()
	case http.MethodDelete:
		_ = os.Remove(h.photoPath(id))
		h.mu.Lock()
		delete(h.cfg.Photos, strconv.Itoa(id))
	default:
		http.Error(w, "méthode non autorisée", 405)
		return
	}
	h.watches[id].Photo = h.photoOf(id)
	h.saveCfg()
	h.pushState()
	h.mu.Unlock()
	w.WriteHeader(204)
}

func (h *Hub) servePhoto(w http.ResponseWriter, r *http.Request) {
	id, err := strconv.Atoi(filepath.Base(r.URL.Path))
	if err != nil || id < 1 || id > maxWatches {
		http.NotFound(w, r)
		return
	}
	b, err := os.ReadFile(h.photoPath(id))
	if err != nil {
		http.NotFound(w, r)
		return
	}
	w.Header().Set("Content-Type", http.DetectContentType(b))
	w.Header().Set("Cache-Control", "max-age=31536000")
	w.Write(b)
}

func (h *Hub) saveCfg() {
	b, _ := json.MarshalIndent(h.cfg, "", "  ")
	if err := writeAtomic(h.cfgPath, b); err != nil {
		log.Printf("ATTENTION : réglages non enregistrés : %v", err)
	}
}

func (h *Hub) logf(format string, a ...any) {
	line := time.Now().Format("15:04:05") + " " + fmt.Sprintf(format, a...)
	log.Println(line)
	if h.logFile != nil {
		fmt.Fprintln(h.logFile, line)
	}
}

func enc(v any) []byte { b, _ := json.Marshal(v); return b }

func (c *client) push(b []byte) {
	select {
	case c.send <- b:
	default: // client trop lent (64 trames en attente) : cette trame est abandonnée plutôt que bloquer le hub
	}
}

// à appeler avec h.mu verrouillé
func (h *Hub) broadcastViewers(v any) {
	b := enc(v)
	for c := range h.viewers {
		c.push(b)
	}
}

func (h *Hub) stateLocked() map[string]any {
	ids := make([]int, 0, len(h.watches))
	for id := range h.watches {
		ids = append(ids, id)
	}
	sort.Ints(ids)
	list := make([]*Watch, 0, len(ids))
	now := time.Now().UnixMilli()
	for _, id := range ids {
		w := h.watches[id]
		w.Conflict = now-w.flapAt < 60000
		list = append(list, w)
	}
	for _, id := range h.refused {
		h.watches[id].Conflict = true
	}
	hist := h.history
	if hist == nil {
		hist = []Message{} // jamais null : la Régie attend une liste
	}
	if len(hist) > 50 {
		hist = hist[len(hist)-50:]
	}
	return map[string]any{"type": "state", "watches": list, "history": hist,
		"settings": map[string]any{"animate": h.animate(), "reveal": h.cfg.Reveal, "count": h.count(),
			"title": h.cfg.PublicTitle, "margin": h.cfg.PublicMargin, "shortcuts": h.shortcuts(), "emo": h.emoOn()},
		"emo": h.emoStateLocked()}
}

func (h *Hub) pushState() { h.broadcastViewers(h.stateLocked()) }

// ---------- Logique ----------

// Durées de l'animation public (ms). Le serveur est l'horloge de référence :
// il planifie chaque envoi dans une file, et la page public suit ce planning.
const (
	animFly  = 1800 // vol + atterrissage (fixe)
	animGap  = 300  // petite pause entre deux animations
	showBase = 2500 // révélation : base…
	showWord = 450  // …+ par mot, pour que la salle ait le temps de lire
	showMin  = 3500
	showMax  = 12000
	showFast = 0.6 // file en retard : révélation raccourcie (mais jamais sous showMin)
)

// Temps de révélation au centre selon la longueur du message
func showTime(text string, late bool) int64 {
	t := int64(showBase + showWord*len(strings.Fields(text)))
	if late {
		t = int64(float64(t) * showFast)
	}
	return max(showMin, min(showMax, t))
}

func (h *Hub) animate() bool { return h.cfg.Animate == nil || *h.cfg.Animate }

// Au moins une page public connectée (à appeler avec h.mu verrouillé)
func (h *Hub) publicOpenLocked() bool {
	for c := range h.viewers {
		if c.role == "public" {
			return true
		}
	}
	return false
}

// Envoi d'un texte, ou d'une émoticône (emo = sa clé, text = son nom)
func (h *Hub) sendMsg(targets []int, text, emo string) {
	h.mu.Lock()
	defer h.mu.Unlock()
	nowT := time.Now()
	now := nowT.UnixMilli()

	// Planification dans la file d'animation
	delay, dur, show := int64(0), int64(0), int64(0)
	if h.animate() {
		start := now
		if h.animBusyUntil > now {
			start = h.animBusyUntil
		}
		delay = start - now
		show = showTime(text, delay > 0) // déjà du retard : révélation raccourcie
		if emo != "" {
			show = showMin // une image se lit d'un coup d'œil
		}
		dur = show + animFly
		h.animBusyUntil = start + dur + animGap
	}
	reveal := h.animate() && h.cfg.Reveal
	if reveal && !h.publicOpenLocked() {
		// Personne ne voit l'animation : retenir le message ne ferait que retarder les montres
		reveal = false
		h.logf("RÉVÉLATION ignorée : aucune page public ouverte, les montres reçoivent tout de suite")
	}
	landing := time.Duration(delay+dur) * time.Millisecond

	h.nextID++
	batchID := h.nextID
	ids := []int{}
	for _, id := range targets {
		w, ok := h.watches[id]
		if !ok {
			continue
		}
		ids = append(ids, id)
		h.nextID++
		m := &Message{MsgID: h.nextID, To: id, Text: text, Time: now, Pending: reveal, Emo: emo}
		w.Last = m
		h.history = append(h.history, *m)
		what := strconv.Quote(text)
		if emo != "" {
			what = "[émoticône « " + text + " »]"
		}
		if reveal {
			h.logf("ENVOI   -> %d (%s) : %s  [révélation : montre dans %.1f s]", id, w.Name, what, landing.Seconds())
			wid, mid := id, m.MsgID
			time.AfterFunc(landing, func() { h.deliverHeld(wid, mid) })
		} else {
			h.logf("ENVOI   -> %d (%s) : %s%s", id, w.Name, what, ifs(w.conn != nil, "", offlineNote))
			h.deliverLocked(w, m)
		}
	}
	if len(ids) == 0 {
		return
	}
	h.broadcastViewers(map[string]any{"type": "send", "batch": map[string]any{
		"id": batchID, "to": ids, "text": text, "emo": emo, "delay": delay, "dur": dur, "show": show, "reveal": reveal}})
	if len(h.history) > 500 {
		h.history = h.history[len(h.history)-500:]
	}
	h.pushState()
}

// Trame « message » (ou « émoticône ») envoyée à une montre
func msgFrame(m *Message) []byte {
	if m.Emo != "" {
		return enc(map[string]any{"type": "img", "msgId": m.MsgID, "key": m.Emo})
	}
	return enc(map[string]any{"type": "msg", "msgId": m.MsgID, "text": m.Text})
}

// ifs : texte conditionnel pour les journaux
func ifs(cond bool, a, b string) string {
	if cond {
		return a
	}
	return b
}

const offlineNote = "  [montre hors ligne, sera livré à la reconnexion]"

func fileExists(p string) bool { _, err := os.Stat(p); return err == nil }

// cleanName : texte saisi sans espaces autour, max caractères au plus
func cleanName(s string, max int) string {
	r := []rune(strings.TrimSpace(s))
	return string(r[:min(len(r), max)])
}

// isImage : photo acceptée (JPEG, PNG ou WebP)
func isImage(b []byte) bool {
	ct := http.DetectContentType(b)
	return ct == "image/jpeg" || ct == "image/png" || ct == "image/webp"
}

// keepUnreadable : copie d'un fichier JSON illisible (édité à la main ?) avant qu'il soit réécrit avec les valeurs par défaut
func keepUnreadable(path string, b []byte) string {
	bad := strings.TrimSuffix(path, ".json") + ".illisible-" + time.Now().Format("20060102-150405") + ".json"
	if err := os.WriteFile(bad, b, 0o644); err != nil {
		return "impossible (" + err.Error() + ")"
	}
	return bad
}

// writeAtomic : écrit dans un fichier temporaire puis le renomme (jamais de fichier à moitié écrit)
func writeAtomic(path string, b []byte) error {
	tmp := path + ".tmp"
	if err := os.WriteFile(tmp, b, 0o644); err != nil {
		return err
	}
	return os.Rename(tmp, path)
}

// versionAtLeast compare des versions « a.b.c » numériquement ("0.10" > "0.2")
func versionAtLeast(v, min string) bool {
	pv, pm := strings.Split(v, "."), strings.Split(min, ".")
	for i := 0; i < len(pm); i++ {
		a, b := 0, 0
		if i < len(pv) {
			a, _ = strconv.Atoi(pv[i])
		}
		b, _ = strconv.Atoi(pm[i])
		if a != b {
			return a > b
		}
	}
	return true
}

// Fin de l'animation en mode révélation : on libère le message vers la montre.
// Chaque message retenu est livré, même si un autre a été envoyé entre-temps (la montre les reçoit dans l'ordre).
// « Effacer l'écran » annule les messages encore retenus.
func (h *Hub) deliverHeld(id int, msgID int64) {
	h.mu.Lock()
	defer h.mu.Unlock()
	w := h.watches[id]
	var m *Message
	for i := len(h.history) - 1; i >= 0; i-- {
		if h.history[i].MsgID == msgID {
			m = &h.history[i]
			break
		}
	}
	last := w.Last != nil && w.Last.MsgID == msgID
	if m == nil && last {
		m = w.Last // sorti de l'historique (500 max) entre-temps : on se fie au dernier message de la montre
	}
	if m == nil || !m.Pending {
		return
	}
	m.Pending = false
	if last {
		w.Last.Pending = false
	}
	h.logf("RÉVÉLÉ  -> %d (%s)%s", id, w.Name, ifs(w.conn != nil, "", offlineNote))
	h.deliverLocked(w, m)
	h.pushState()
}

func (h *Hub) clearWatches(targets []int) {
	h.mu.Lock()
	defer h.mu.Unlock()
	for _, id := range targets {
		for i := range h.history {
			if h.history[i].To == id && h.history[i].Pending {
				h.history[i].Pending = false // révélation annulée
			}
		}
		if w, ok := h.watches[id]; ok {
			w.Last = nil
			if w.conn != nil {
				w.conn.push(enc(map[string]any{"type": "clear"}))
			}
		}
	}
	h.broadcastViewers(map[string]any{"type": "cleared", "ids": targets})
	h.pushState()
}

// à appeler avec h.mu verrouillé. Journal batterie toutes les 5 min (pour mesurer l'autonomie).
func (h *Hub) setPower(w *Watch, m inMsg, battery int) {
	w.Battery, w.MilliV, w.USB, w.Charging = battery, m.MV, m.USB, m.Chg
	if now := time.Now().UnixMilli(); !w.Sim && m.MV > 0 && now-w.lastBatLog >= 5*60*1000 {
		w.lastBatLog = now
		h.logf("BATTERIE montre %d : %d%% %.2fV%s", w.ID, battery, float64(m.MV)/1000,
			ifs(m.USB, " (USB branché)", " (sur batterie)"))
	}
}

func (h *Hub) watchHello(c *client, id, battery int, sim bool, m inMsg) {
	h.mu.Lock()
	defer h.mu.Unlock()
	w := h.watches[id]
	now := time.Now().UnixMilli()
	// Même connexion, même numéro : la montre publie son nouvel état (luminosité, Wi-Fi), ce n'est pas une connexion
	if w.conn == c {
		w.FW = m.FW
		w.WiFi, w.RSSI, w.Lum, w.Slot = m.WiFi, m.RSSI, m.Lum, -1
		if m.Slot != nil {
			w.Slot = *m.Slot
		}
		h.setPower(w, m, battery)
		w.LastSeen = now
		h.pushState()
		return
	}
	delete(h.refused, c)
	// La montre a changé de numéro (menu) sur la même connexion : on libère l'ancienne case
	if old, ok := h.watches[c.id]; ok && c.id != id && old.conn == c {
		old.conn = nil
		old.Online = false
		h.logf("CHANGEMENT de numéro : montre %d devient %d", c.id, id)
	}
	c.id = 0
	if w.conn != nil {
		switch {
		case sim && !w.Sim:
			// Le simulateur ne prend jamais la place d'une vraie montre
			h.logf("SIMULATEUR : numéro %d déjà pris par une vraie montre, refusé", id)
			c.push(enc(map[string]any{"type": "taken", "id": id}))
			h.pushState()
			return
		case !sim && !w.Sim && m.MAC != "" && w.mac != "" && m.MAC != w.mac:
			// Une autre montre a déjà ce numéro : on garde la première, la seconde l'affiche et attend un autre numéro
			h.refused[c] = id
			h.logf("ATTENTION : une deuxième montre (%s) annonce le numéro %d, déjà pris par %s : refusée", m.MAC, id, w.mac)
			c.push(enc(map[string]any{"type": "taken", "id": id}))
			h.pushState()
			return
		case !sim && !w.Sim && (m.MAC == "" || w.mac == ""):
			// Firmware sans adresse : même montre qui revient, ou deux montres qui se chassent (remplacements rapprochés)
			if now-w.replacedAt < 30000 {
				w.flapAt = now
			}
			w.replacedAt = now
			h.logf("ATTENTION : nouvelle connexion pour le numéro %d, l'ancienne est fermée (deux montres avec ce numéro ?)", id)
		}
		w.conn.conn.Close() // même montre qui revient (redémarrage), ou une vraie montre qui remplace le simulateur
	}
	c.id = id
	w.conn = c
	w.mac = m.MAC
	w.Online = true
	w.Sim = sim
	// Nouvelle connexion : l'état de mise à jour précédent n'a plus de sens (la montre a redémarré)
	if w.OTA == "redémarrage…" || strings.HasPrefix(w.OTA, "mise à jour") {
		h.logf("MISE À JOUR montre %d : terminée, firmware %s", id, m.FW)
	}
	w.FW = m.FW
	w.OTA = ""
	w.WiFi, w.RSSI, w.Lum, w.Slot = m.WiFi, m.RSSI, m.Lum, -1
	if m.Slot != nil {
		w.Slot = *m.Slot
	}
	w.netCap = m.NetCap
	h.netHelloLocked(w)
	w.lastBatLog = 0
	h.setPower(w, m, battery)
	w.LastSeen = now
	h.logf("CONNEXION montre %d (%s)%s%s", id, w.Name, ifs(sim, " [simulateur]", ""),
		ifs(m.FW != "", " firmware "+m.FW, ""))
	// Émoticônes : la montre compare avec ce qu'elle a et télécharge ce qui manque (elle renvoie son état ensuite)
	w.emoCap, w.emoBase, w.emoImp, w.emoSync, w.emoErr = m.EmoCap, nil, nil, "", ""
	if w.emoCap && !sim {
		c.push(h.emoSyncFrame())
	}
	h.emoStatusLocked(w)
	// Re-livre le dernier message s'il n'a pas été confirmé (sauf une émoticône absente : elle arriverait en retard)
	if w.Last != nil && !w.Last.Acked && !w.Last.Pending && !w.Last.Missing {
		h.deliverLocked(w, w.Last)
	}
	h.pushState()
}

func (h *Hub) watchGone(c *client) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if _, ok := h.refused[c]; ok {
		delete(h.refused, c)
		h.pushState()
	}
	if w, ok := h.watches[c.id]; ok && w.conn == c {
		w.conn = nil
		w.Online = false
		h.logf("DÉCONNEXION montre %d (%s)", w.ID, w.Name)
		h.pushState()
	}
}

func (h *Hub) watchAck(c *client, msgID int64) {
	h.mu.Lock()
	defer h.mu.Unlock()
	w, ok := h.watches[c.id]
	if !ok {
		return
	}
	now := time.Now().UnixMilli()
	if w.Last != nil && w.Last.MsgID == msgID {
		w.Last.Acked = true
		w.Last.AckAt = now
	}
	for i := len(h.history) - 1; i >= 0; i-- {
		if h.history[i].MsgID == msgID {
			h.history[i].Acked = true
			h.history[i].AckAt = now
			break
		}
	}
	h.logf("REÇU    <- %d (%s) msg %d", w.ID, w.Name, msgID)
	h.broadcastViewers(map[string]any{"type": "ack", "msgId": msgID, "id": w.ID})
	h.pushState()
}

func (h *Hub) watchBeat(c *client, battery int, m inMsg) {
	h.mu.Lock()
	defer h.mu.Unlock()
	if w, ok := h.watches[c.id]; ok && w.conn == c {
		h.setPower(w, m, battery)
		if m.RSSI != 0 {
			w.RSSI = m.RSSI
		}
		w.LastSeen = time.Now().UnixMilli()
		h.pushState()
	}
}

// Retour de mise à jour sans fil envoyé par la montre
func (h *Hub) watchOta(c *client, m inMsg) {
	h.mu.Lock()
	defer h.mu.Unlock()
	w, ok := h.watches[c.id]
	if !ok {
		return
	}
	switch m.State {
	case "start":
		w.OTA = "mise à jour 0%"
		h.logf("MISE À JOUR montre %d : début", w.ID)
	case "progress":
		if m.Pct != nil {
			w.OTA = "mise à jour " + strconv.Itoa(*m.Pct) + "%"
		}
	case "ok":
		w.OTA = "redémarrage…"
		h.logf("MISE À JOUR montre %d : OK, redémarrage", w.ID)
	case "refused":
		w.OTA = "refusée : " + m.Err
		h.logf("MISE À JOUR montre %d refusée : %s", w.ID, m.Err)
	case "error":
		w.OTA = "échec : " + m.Err
		h.logf("MISE À JOUR montre %d en échec : %s", w.ID, m.Err)
	}
	h.pushState()
}

// Wi-Fi depuis la Régie (firmware 0.5.0 et plus) : tester un réseau (aller-retour) ou passer sur un autre réseau.
// La montre quitte Improlex le temps de l'opération ; on sait comment ça s'est passé à sa reconnexion.
func (h *Hub) netCmd(targets []int, kind string, slot int) {
	h.mu.Lock()
	defer h.mu.Unlock()
	n := strconv.Itoa(slot + 1)
	for _, id := range targets {
		w, ok := h.watches[id]
		if !ok || w.conn == nil || w.Sim {
			continue
		}
		switch {
		case !w.netCap:
			w.Net = "firmware 0.5.0 requis"
		case slot >= len(w.WiFi) || w.WiFi[slot] == "":
			w.Net = "réseau " + n + " vide"
		case slot == w.Slot:
			w.Net = "déjà sur le réseau " + n
		default:
			test := kind == "wifi-test"
			at := time.Now().UnixMilli()
			w.netJob, w.netSlot, w.netAt = kind, slot, at
			w.Net = ifs(test, "test réseau "+n+"…", "passage au réseau "+n+"…")
			h.logf("WI-FI montre %d : %s %d (%s)", id, ifs(test, "test du réseau", "passage sur le réseau"), slot+1, w.WiFi[slot])
			w.conn.push(enc(map[string]any{"type": kind, "slot": slot}))
			// Test : 15 s de connexion + 3 s d'écoute, puis retour. Passage : le temps de déplacer le laptop.
			wait := 4 * time.Minute
			if test {
				wait = 60 * time.Second
			}
			time.AfterFunc(wait, func() {
				h.mu.Lock()
				defer h.mu.Unlock()
				if w.netJob == kind && w.netAt == at {
					w.netJob = ""
					w.Net = ifs(test, "test réseau "+n, "réseau "+n) + " : sans nouvelles"
					h.pushState()
				}
			})
		}
	}
	h.pushState()
}

// à appeler avec h.mu verrouillé, à chaque nouvelle connexion de la montre
func (h *Hub) netHelloLocked(w *Watch) {
	n := strconv.Itoa(w.netSlot + 1)
	switch w.netJob {
	case "wifi-test": // le résultat suit (wifi-result)
	case "wifi-use":
		w.netJob = ""
		if w.Slot == w.netSlot {
			w.Net = "passée sur le réseau " + n
		} else {
			w.Net = "réseau " + n + " : échec (Improlex absent ?)"
		}
		h.logf("WI-FI montre %d : %s%s", w.ID, w.Net, ifs(w.Slot != w.netSlot, ", revenue sur le réseau "+strconv.Itoa(w.Slot+1), ""))
	default:
		w.Net = ""
	}
}

// Résultat du test d'un réseau, envoyé par la montre revenue sur son réseau
func (h *Hub) watchNetResult(c *client, m inMsg) {
	h.mu.Lock()
	defer h.mu.Unlock()
	w, ok := h.watches[c.id]
	if !ok || w.conn != c || m.Slot == nil || *m.Slot < 0 || *m.Slot > 2 {
		return
	}
	r := "test réseau " + strconv.Itoa(*m.Slot+1) + " : "
	switch {
	case m.OK:
		r += "OK, " + strconv.Itoa(m.RSSI) + " dBm" + ifs(m.Srv, ", Improlex vu", "")
	case m.Why == "absent":
		r += "introuvable"
	case m.Why == "refused":
		r += "refusé (mot de passe ?)"
	default:
		r += "échec"
	}
	w.netJob, w.Net = "", r
	h.logf("WI-FI montre %d : %s", w.ID, r)
	h.pushState()
}

// Commande de réglage vers des montres connectées (firmware 0.2 minimum).
// otaFW : version du firmware envoyé en mise à jour ("" si ce n'est pas une mise à jour).
func (h *Hub) toWatches(targets []int, v any, otaFW string) {
	isOta := otaFW != ""
	h.mu.Lock()
	defer h.mu.Unlock()
	b := enc(v)
	for _, id := range targets {
		w, ok := h.watches[id]
		if !ok || w.conn == nil || w.Sim {
			continue
		}
		if !versionAtLeast(w.FW, "0.2") {
			w.OTA = "firmware " + w.FW + " trop ancien : un flash USB est nécessaire"
			continue
		}
		// Avant 0.2.7, le Wi-Fi n°1 venait du firmware lui-même : un firmware sans mot de passe le lui ferait perdre
		if isOta && versionAtLeast(otaFW, "0.2.7") && !versionAtLeast(w.FW, "0.2.7") {
			w.OTA = "firmware " + w.FW + " : branche-la d'abord une fois en USB (page Installation), sinon elle perdrait son Wi-Fi"
			continue
		}
		if isOta {
			w.OTA = "demandée…"
			conn := w.conn
			time.AfterFunc(30*time.Second, func() {
				h.mu.Lock()
				defer h.mu.Unlock()
				if w.conn == conn && w.OTA == "demandée…" {
					w.OTA = "pas de réponse de la montre"
					h.pushState()
				}
			})
		}
		w.conn.push(b)
	}
	h.pushState()
}

func (h *Hub) firmwarePath() string { return filepath.Join(h.dataDir, "firmware.bin") }

// POST /api/firmware : dépose le fichier firmware.bin (mise à jour sans fil) ; GET : infos
func (h *Hub) serveFirmwareAPI(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", "application/json")
	if r.Method == http.MethodPost {
		b, err := io.ReadAll(io.LimitReader(r.Body, 3<<20+1))
		if err != nil || len(b) < 1024 || len(b) > 3<<20 || b[0] != 0xE9 || fwVersion(b) == "?" {
			http.Error(w, `{"error":"fichier firmware invalide"}`, 400)
			return
		}
		if err := writeAtomic(h.firmwarePath(), b); err != nil {
			http.Error(w, `{"error":"écriture impossible"}`, 500)
			return
		}
		h.mu.Lock()
		h.logf("FIRMWARE déposé (%d Ko, version %s)", len(b)/1024, fwVersion(b))
		h.mu.Unlock()
	}
	if b, err := os.ReadFile(h.firmwarePath()); err == nil {
		st, _ := os.Stat(h.firmwarePath())
		w.Write(enc(map[string]any{"present": true, "size": len(b), "version": fwVersion(b), "date": st.ModTime().UnixMilli()}))
		return
	}
	w.Write(enc(map[string]any{"present": false}))
}

// Version lue dans le firmware : chaîne "SWFW:x.y.z" incluse par le firmware
func fwVersion(b []byte) string {
	i := bytes.Index(b, []byte("SWFW:"))
	if i < 0 {
		return "?"
	}
	j := i + 5
	for j < len(b) && j < i+25 && b[j] != 0 {
		j++
	}
	return string(b[i+5 : j])
}

// ---------- WebSocket ----------

var upgrader = websocket.Upgrader{
	ReadBufferSize: 1024, WriteBufferSize: 1024,
	// Origine vérifiée dans serveWS pour la Régie et l'installation ; les montres envoient « Origin: file:// »
	CheckOrigin: func(r *http.Request) bool { return true },
}

type inMsg struct {
	Type      string          `json:"type"`
	ID        int             `json:"id"`
	Battery   *int            `json:"battery"`
	MsgID     int64           `json:"msgId"`
	Sim       bool            `json:"sim"`
	MV        int             `json:"mv"`
	USB       bool            `json:"usb"`
	Chg       bool            `json:"chg"`
	FW        string          `json:"fw"`
	Targets   json.RawMessage `json:"targets"`
	Text      string          `json:"text"`
	Name      string          `json:"name"`
	Animate   bool            `json:"animate"`
	Reveal    bool            `json:"reveal"`
	WiFi      []string        `json:"wifi"`
	Slot      *int            `json:"slot"`
	RSSI      int             `json:"rssi"`
	Lum       int             `json:"lum"`
	Value     int             `json:"value"`
	SSID      string          `json:"ssid"`
	Pass      string          `json:"pass"`
	State     string          `json:"state"`
	Pct       *int            `json:"pct"`
	Err       string          `json:"err"`
	Nets      []netIn         `json:"nets"`
	Port      string          `json:"port"`
	Count     int             `json:"count"`
	Title     *string         `json:"title"`
	Margin    *int            `json:"margin"`
	Musician  *bool           `json:"musician"`
	Shortcuts *bool           `json:"shortcuts"`
	Emo       string          `json:"emo"`    // admin : id de l'émoticône à envoyer
	EmoOn     *bool           `json:"emoOn"`  // admin : bouton Émoticônes de la Régie
	EmoCap    bool            `json:"emoCap"` // montre : firmware avec émoticônes
	Base      []string        `json:"base"`   // montre : clés des emplacements de base…
	Imp       []string        `json:"imp"`    // …et des emplacements d'imports ("" = libre)
	Done      int             `json:"done"`   // montre : téléchargement en cours (images faites / à faire)
	Total     int             `json:"total"`
	MAC       string          `json:"mac"`    // montre : adresse Wi-Fi (repère une même montre qui revient)
	NetCap    bool            `json:"netCap"` // montre : sait tester un réseau et passer sur un autre
	OK        bool            `json:"ok"`     // montre : résultat du test d'un réseau…
	Why       string          `json:"why"`    // …"absent", "refused" ou "fail" en cas d'échec
	Srv       bool            `json:"srv"`    // …annonce d'Improlex entendue sur ce réseau
}

// Réseau saisi dans la page /install (keep : mot de passe vide = garder celui déjà enregistré)
type netIn struct {
	SSID string `json:"ssid"`
	Pass string `json:"pass"`
	Keep bool   `json:"keep"`
}

func (h *Hub) resolveTargets(raw json.RawMessage) []int {
	var s string
	if json.Unmarshal(raw, &s) == nil && s == "all" {
		h.mu.Lock()
		ids := []int{}
		for id := range h.watches {
			ids = append(ids, id)
		}
		h.mu.Unlock()
		sort.Ints(ids)
		return ids
	}
	var ids []int
	_ = json.Unmarshal(raw, &ids)
	// sans doublon : un même destinataire deux fois figerait sa case sur la page public
	seen, out := map[int]bool{}, ids[:0]
	for _, id := range ids {
		if !seen[id] {
			seen[id] = true
			out = append(out, id)
		}
	}
	return out
}

func (h *Hub) serveWS(w http.ResponseWriter, r *http.Request) {
	role := r.URL.Query().Get("role")
	if role != "watch" && role != "admin" && role != "public" && role != "install" {
		http.Error(w, "role invalide", 400)
		return
	}
	if (role == "admin" || role == "install") && !sameOrigin(r) {
		http.Error(w, "connexion venue d'un autre site", http.StatusForbidden)
		return
	}
	if (role == "admin" || role == "install") && !h.authed(r) {
		http.Error(w, "mot de passe requis", http.StatusUnauthorized)
		return
	}
	conn, err := upgrader.Upgrade(w, r, nil)
	if err != nil {
		return
	}
	c := &client{conn: conn, send: make(chan []byte, 64), role: role}

	if role == "install" {
		h.mu.Lock()
		h.installers[c] = true
		h.mu.Unlock()
		h.inst.broadcast()
	} else if role != "watch" {
		h.mu.Lock()
		h.viewers[c] = true
		c.push(enc(h.stateLocked()))
		h.mu.Unlock()
	}

	// Écriture
	done := make(chan struct{})
	go func() {
		t := time.NewTicker(pingInterval)
		defer func() { t.Stop(); conn.Close() }()
		for {
			select {
			case b := <-c.send:
				conn.SetWriteDeadline(time.Now().Add(writeWait))
				if conn.WriteMessage(websocket.TextMessage, b) != nil {
					return
				}
			case <-t.C:
				conn.SetWriteDeadline(time.Now().Add(writeWait))
				if conn.WriteMessage(websocket.PingMessage, nil) != nil {
					return
				}
			case <-done:
				return
			}
		}
	}()

	// Lecture
	conn.SetReadLimit(4096)
	conn.SetReadDeadline(time.Now().Add(pongWait))
	conn.SetPongHandler(func(string) error { conn.SetReadDeadline(time.Now().Add(pongWait)); return nil })
	for {
		_, data, err := conn.ReadMessage()
		if err != nil {
			break
		}
		conn.SetReadDeadline(time.Now().Add(pongWait))
		var m inMsg
		if json.Unmarshal(data, &m) != nil {
			continue
		}
		h.handle(c, m)
	}
	close(done)
	if role == "watch" {
		h.watchGone(c)
	} else {
		h.mu.Lock()
		delete(h.viewers, c)
		delete(h.installers, c)
		h.mu.Unlock()
	}
}

func (h *Hub) handle(c *client, m inMsg) {
	bat := -1
	if m.Battery != nil {
		bat = *m.Battery
	}
	switch c.role {
	case "watch":
		switch m.Type {
		case "hello":
			if m.ID >= 1 && m.ID <= maxWatches {
				h.watchHello(c, m.ID, bat, m.Sim, m)
			}
		case "hb":
			h.watchBeat(c, bat, m)
		case "ack":
			h.watchAck(c, m.MsgID)
		case "nack": // émoticône absente de la montre
			h.watchNack(c, m.MsgID)
		case "emo-state":
			h.watchEmoState(c, m)
		case "ota":
			h.watchOta(c, m)
		case "wifi-result":
			h.watchNetResult(c, m)
		case "wifi-refused":
			h.mu.Lock()
			if w, ok := h.watches[c.id]; ok && w.conn == c {
				w.OTA = "réseau en cours d'utilisation : non modifié"
				h.pushState()
			}
			h.mu.Unlock()
		}
	case "admin":
		switch m.Type {
		case "send":
			if m.Emo != "" {
				h.mu.Lock()
				e := h.emo.byID[m.Emo]
				h.mu.Unlock()
				if e != nil {
					h.sendMsg(h.resolveTargets(m.Targets), e.Name, e.Key)
				}
				return
			}
			text := []rune(strings.TrimSpace(m.Text))
			if len(text) == 0 {
				return
			}
			if len(text) > maxText {
				text = text[:maxText]
			}
			h.sendMsg(h.resolveTargets(m.Targets), string(text), "")
		case "clear":
			h.clearWatches(h.resolveTargets(m.Targets))
		case "emo-wipe":
			h.emoWipe(h.resolveTargets(m.Targets))
		case "wifi":
			if m.Slot != nil && *m.Slot >= 0 && *m.Slot <= 2 && len(m.SSID) <= 32 && len(m.Pass) <= 63 {
				h.toWatches(h.resolveTargets(m.Targets), map[string]any{"type": "wifi", "slot": *m.Slot, "ssid": m.SSID, "pass": m.Pass}, "")
				h.mu.Lock()
				h.logf("RÉGLAGE Wi-Fi réseau %d = %q envoyé", *m.Slot+1, m.SSID)
				h.mu.Unlock()
			}
		case "wifi-test", "wifi-use":
			if m.Slot != nil && *m.Slot >= 0 && *m.Slot <= 2 {
				h.netCmd(h.resolveTargets(m.Targets), m.Type, *m.Slot)
			}
		case "lum":
			if m.Value >= 10 && m.Value <= 100 {
				h.toWatches(h.resolveTargets(m.Targets), map[string]any{"type": "lum", "value": m.Value}, "")
			}
		case "ota":
			if b, err := os.ReadFile(h.firmwarePath()); err == nil {
				h.toWatches(h.resolveTargets(m.Targets), map[string]any{"type": "ota"}, fwVersion(b))
			}
		case "settings":
			h.mu.Lock()
			a := m.Animate
			h.cfg.Animate = &a
			h.cfg.Reveal = m.Reveal
			h.saveCfg()
			h.logf("RÉGLAGES animation=%v révélation=%v", a, m.Reveal)
			h.pushState()
			h.mu.Unlock()
		case "display": // composition et page public
			h.mu.Lock()
			if m.Count >= 1 && m.Count <= maxWatches {
				h.cfg.Count = m.Count
			}
			if m.Title != nil {
				h.cfg.PublicTitle = cleanName(*m.Title, 80)
			}
			if m.Margin != nil {
				h.cfg.PublicMargin = max(0, min(15, *m.Margin))
			}
			if m.Shortcuts != nil {
				h.cfg.Shortcuts = m.Shortcuts
			}
			if m.EmoOn != nil {
				h.cfg.Emoticones = m.EmoOn
			}
			h.saveCfg()
			h.pushState()
			h.mu.Unlock()
		case "rename":
			h.mu.Lock()
			if w, ok := h.watches[m.ID]; ok {
				h.cfg.Names[strconv.Itoa(m.ID)] = cleanName(m.Name, 40)
				w.Name = h.nameOf(m.ID)
				if m.Musician != nil {
					h.setMusician(m.ID, *m.Musician)
				}
				h.saveCfg()
				h.pushState()
			}
			h.mu.Unlock()
		}
	case "install":
		switch m.Type {
		case "install-wifi":
			if err := h.setInstallWiFi(m.Nets); err != nil {
				c.push(enc(map[string]any{"type": "install-error", "error": err.Error()}))
				return
			}
			h.inst.retryErrors() // une montre restée branchée en attendant le Wi-Fi est reprise
		case "install-retry":
			h.inst.retry(m.Port)
		}
	}
}

// ---------- Utilitaires ----------

func localIPs() []string {
	var out []string
	ifaces, _ := net.Interfaces()
	for _, i := range ifaces {
		if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 {
			continue
		}
		addrs, _ := i.Addrs()
		for _, a := range addrs {
			if ipn, ok := a.(*net.IPNet); ok && ipn.IP.To4() != nil {
				out = append(out, ipn.IP.String())
			}
		}
	}
	return out
}

func openBrowser(url string) {
	var cmd *exec.Cmd
	switch runtime.GOOS {
	case "darwin":
		cmd = exec.Command("open", url)
	case "windows":
		cmd = exec.Command("rundll32", "url.dll,FileProtocolHandler", url)
	default:
		cmd = exec.Command("xdg-open", url)
	}
	_ = cmd.Start()
}

func dataDir() string {
	exe, err := os.Executable()
	if err != nil {
		return "."
	}
	d := filepath.Dir(exe)
	// go run : exécutable temporaire -> utiliser le dossier courant
	if filepath.Base(filepath.Dir(d)) == "go-build" || filepath.HasPrefix(d, os.TempDir()) {
		return "."
	}
	return d
}

// Annonce UDP en broadcast : les montres découvrent le laptop sans IP fixe.
// L'annonce part de l'adresse de chaque interface vers SON adresse de broadcast (ex. 192.168.0.255) :
// elle sort ainsi sur le bon réseau même quand un VPN capte la route par défaut.
func announce(port int) {
	msg := []byte(fmt.Sprintf("STAGEWATCH %d", port))
	for {
		ifaces, _ := net.Interfaces()
		for _, i := range ifaces {
			if i.Flags&net.FlagUp == 0 || i.Flags&net.FlagLoopback != 0 || i.Flags&net.FlagBroadcast == 0 {
				continue // les VPN (utun) n'ont pas de broadcast : ignorés
			}
			addrs, _ := i.Addrs()
			for _, a := range addrs {
				ipn, ok := a.(*net.IPNet)
				if !ok || ipn.IP.To4() == nil {
					continue
				}
				ip4, mask := ipn.IP.To4(), ipn.Mask[len(ipn.Mask)-4:]
				bcast := make(net.IP, 4)
				for k := 0; k < 4; k++ {
					bcast[k] = ip4[k] | ^mask[k]
				}
				c, err := net.DialUDP("udp4", &net.UDPAddr{IP: ip4}, &net.UDPAddr{IP: bcast, Port: 47808})
				if err != nil {
					continue
				}
				c.Write(msg)
				c.Close()
			}
		}
		time.Sleep(time.Second)
	}
}

func main() {
	log.SetFlags(0)
	setConsoleTitle("Improlex")
	port := flag.Int("port", 0, "port HTTP/WebSocket (par défaut : 47800, ou le suivant libre)")
	noBrowser := flag.Bool("no-browser", false, "ne pas ouvrir le navigateur")
	resetPw := flag.Bool("reset-password", false, "mot de passe oublié : remet « "+defaultPassword+" » et l'active")
	flag.Parse()

	h := newHub(dataDir())
	if *resetPw {
		h.mu.Lock()
		h.cfg.Auth.Disabled = false
		h.cfg.Auth.Salt = randHex(16)
		h.cfg.Auth.Hash = hashPass(h.cfg.Auth.Salt, defaultPassword)
		h.saveCfg()
		h.logf("ACCÈS : mot de passe remis à « %s » (-reset-password)", defaultPassword)
		h.mu.Unlock()
	}
	h.inst = newInstaller(h)
	go h.inst.run()
	sub, _ := fs.Sub(webFS, "web")
	files := http.FileServer(http.FS(sub))

	mux := http.NewServeMux()
	// Ouverts : page public, photos, montres (WebSocket role=watch, firmware). Tout le reste : mot de passe.
	mux.HandleFunc("/ws", h.serveWS) // vérifie le mot de passe pour les rôles admin et install
	mux.HandleFunc("/api/photo", h.protect(h.servePhotoAPI))
	mux.HandleFunc("/photo/", h.servePhoto)
	mux.HandleFunc("/emo/", h.serveEmo) // images des émoticônes : page public et montres (sans mot de passe)
	mux.HandleFunc("/api/emo", h.protect(h.serveEmoAPI))
	mux.HandleFunc("/api/firmware", h.protect(h.serveFirmwareAPI))
	mux.HandleFunc("/api/setups", h.protect(h.serveSetupsAPI))
	mux.HandleFunc("/api/password", h.protect(h.servePasswordAPI))
	mux.HandleFunc("/logout", h.serveLogout)
	mux.HandleFunc("/firmware.bin", func(w http.ResponseWriter, r *http.Request) {
		// Lu en mémoire et envoyé d'un bloc : le client de mise à jour de l'ESP32 parle HTTP/1.0
		b, err := os.ReadFile(h.firmwarePath())
		if err != nil {
			http.NotFound(w, r)
			return
		}
		h.mu.Lock()
		h.logf("FIRMWARE envoyé à %s (%d Ko)", r.RemoteAddr, len(b)/1024)
		h.mu.Unlock()
		w.Header().Set("Content-Type", "application/octet-stream")
		w.Header().Set("Content-Length", strconv.Itoa(len(b)))
		w.Write(b)
	})
	mux.HandleFunc("/api/info", h.protect(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		w.Write(enc(map[string]any{"ips": localIPs(), "port": *port, "version": appVersion}))
	}))
	// Pages et scripts : jamais de cache, pour que le navigateur prenne toujours la version de l'exécutable lancé.
	noCache := func(w http.ResponseWriter) { w.Header().Set("Cache-Control", "no-store") }
	page := func(name string) http.HandlerFunc {
		return func(w http.ResponseWriter, r *http.Request) {
			noCache(w)
			r.URL.Path = "/" + name + ".html"
			files.ServeHTTP(w, r)
		}
	}
	mux.HandleFunc("/favicon.ico", func(w http.ResponseWriter, r *http.Request) {
		http.Redirect(w, r, "/crown.png", http.StatusMovedPermanently)
	})
	mux.HandleFunc("/admin", h.protect(page("admin")))
	mux.HandleFunc("/public", page("public"))
	mux.HandleFunc("/sim", h.protect(page("sim")))
	mux.HandleFunc("/install", h.protect(page("install")))
	mux.HandleFunc("/login", h.serveLogin(page("login")))
	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/" {
			http.Redirect(w, r, "/admin", http.StatusFound)
			return
		}
		// Les pages ne passent que par leurs adresses (/admin, /sim…), jamais par leur fichier .html
		if strings.HasSuffix(r.URL.Path, ".html") || strings.HasSuffix(r.URL.Path, "/") {
			http.NotFound(w, r)
			return
		}
		noCache(w)
		files.ServeHTTP(w, r)
	})

	// Port : celui demandé, sinon 47800 ou le premier libre jusqu'à 47809.
	// On teste aussi 127.0.0.1 : une autre app peut n'écouter que là, et masquer Improlex dans le navigateur.
	var ln net.Listener
	var err error
	tryPort := func(p int) (net.Listener, error) {
		if probe, e := net.Listen("tcp", fmt.Sprintf("127.0.0.1:%d", p)); e != nil {
			return nil, e
		} else {
			probe.Close()
		}
		return net.Listen("tcp", fmt.Sprintf(":%d", p))
	}
	if *port != 0 {
		ln, err = tryPort(*port)
	} else {
		for p := 47800; p < 47810; p++ {
			if ln, err = tryPort(p); err == nil {
				*port = p
				break
			}
		}
	}
	if err != nil {
		fmt.Printf("\nImpossible d'ouvrir le port %d (Improlex est peut-être déjà lancé, ou le port est utilisé par une autre app)\n%v\n\nAppuie sur Entrée pour fermer.", *port, err)
		fmt.Scanln()
		os.Exit(1)
	}

	fmt.Println("==============================================")
	fmt.Println("  Improlex " + appVersion + " est lancé")
	fmt.Println("==============================================")
	fmt.Printf("  Régie  : http://localhost:%d/admin\n", *port)
	fmt.Printf("  Public : http://localhost:%d/public\n", *port)
	h.mu.Lock()
	if !h.cfg.Auth.Disabled && hashPass(h.cfg.Auth.Salt, defaultPassword) == h.cfg.Auth.Hash {
		fmt.Printf("  Mot de passe : %s (à changer dans la Régie, Réglages › Accès)\n", defaultPassword)
	}
	h.mu.Unlock()
	fmt.Println("  Adresses de ce laptop (les montres visent l'une d'elles) :")
	for _, ip := range localIPs() {
		fmt.Printf("     ws://%s:%d/ws\n", ip, *port)
	}
	fmt.Println("  Ferme cette fenêtre pour arrêter.")
	fmt.Println("==============================================")

	go announce(*port)

	if !*noBrowser {
		go func() {
			time.Sleep(400 * time.Millisecond)
			openBrowser(fmt.Sprintf("http://localhost:%d/admin", *port))
		}()
	}
	log.Fatal(http.Serve(ln, mux))
}
