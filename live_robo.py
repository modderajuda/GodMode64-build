# -*- coding: utf-8 -*-
"""
Robô Limpador - ligação à TikTok LIVE
-------------------------------------
Liga-se à tua LIVE do TikTok e envia os presentes, seguidores, gostos e partilhas
para o jogo (Modo Live ligado nas Configurações do jogo).

Como usar no próprio telemóvel (Termux):
    pkg install python
    pip install TikTokLive
    python live_robo.py @teu_utilizador

Ou num PC na mesma rede Wi-Fi que o telemóvel:
    pip install TikTokLive
    python live_robo.py @teu_utilizador 192.168.1.50      (o endereço aparece no jogo, no menu de pausa)

Edita a tabela PRESENTES abaixo para escolher que presente faz o quê.
O script mostra no ecrã o nome exato de cada presente que chega, para poderes copiar.
"""
import sys, asyncio, urllib.parse, urllib.request

from TikTokLive import TikTokLiveClient
from TikTokLive.events import ConnectEvent, GiftEvent, FollowEvent, LikeEvent, ShareEvent, DisconnectEvent

# ------------------------------------------------------------------ configuração
# nome do presente no TikTok (como aparece no ecrã deste script)  ->  efeito no jogo
#   s1..s5 = sujar (do mais fraco ao mais forte)      h1..h5 = ajudar (do mais fraco ao mais forte)
PRESENTES = {
    "Rose":            "s1",   # sujeira à volta do robô
    "Finger Heart":    "s2",   # café derramado
    "Doughnut":        "s3",   # invasão de bichos (gato, cão ou rato com lama)
    "Hand Hearts":     "s4",   # tornado de lixo
    "Galaxy":          "s5",   # tempestade de lama
    "GG":              "h1",   # turbo 10 s
    "Ice Cream Cone":  "h2",   # escova gigante 12 s
    "Perfume":         "h3",   # bateria cheia + íman de lixo
    "Money Gun":       "h4",   # 3 robôs ajudantes durante 20 s
    "Corgi":           "h5",   # limpeza automática 12 s
}
# nomes que aparecem na legenda do jogo (só letras A-Z, números e espaços)
LEGENDA = {
    "s1": "ROSA", "s2": "CORACAO", "s3": "DONUT", "s4": "MAOS CORACAO", "s5": "GALAXIA",
    "h1": "GG", "h2": "SORVETE", "h3": "PERFUME", "h4": "PISTOLA", "h5": "CORGI",
    "follow": "SEGUIR", "like": "100 CURTIDAS", "share": "COMPARTILHAR",
}
# o ícone que aparece no jogo é escolhido pelo nome da legenda: ROSA, CORACAO, MAOS, DONUT, GALAXIA, GG,
# SORVETE, PERFUME, PISTOLA/DINHEIRO, CORGI/CACHORRO, COROA, ESTRELA (outro nome = caixa de presente)
_FIM_LEGENDA = {
}
GOSTOS_POR_EVENTO = 100        # a cada 100 gostos, um evento "like"
PORTA = 8765
# ------------------------------------------------------------------

if len(sys.argv) < 2:
    print("Uso: python live_robo.py @utilizador [endereco_do_telemovel]")
    sys.exit(1)
UTILIZADOR = sys.argv[1] if sys.argv[1].startswith("@") else "@" + sys.argv[1]
JOGO = "http://%s:%d" % (sys.argv[2] if len(sys.argv) > 2 else "127.0.0.1", PORTA)

estado = {"legenda": False}

def enviar(caminho, params):
    url = JOGO + caminho + "?" + urllib.parse.urlencode(params)
    try:
        urllib.request.urlopen(url, timeout=4).read()
        return True
    except Exception as e:
        print("  ! o jogo não respondeu (%s). O jogo está aberto com o Modo Live ligado?" % e)
        return False

def enviar_legenda():
    if not estado["legenda"] and enviar("/legenda", LEGENDA):
        estado["legenda"] = True
        print("  legenda dos presentes enviada para o jogo")

async def evento(tipo, user, qtd=1, presente=""):
    print("-> %-6s %-20s x%d %s" % (tipo, user, qtd, presente))
    await asyncio.to_thread(enviar_legenda)
    await asyncio.to_thread(enviar, "/evento", {"tipo": tipo, "user": user, "qtd": qtd, "presente": presente})

client = TikTokLiveClient(unique_id=UTILIZADOR)
gostos = {"total": 0}

@client.on(ConnectEvent)
async def on_connect(event):
    print("Ligado à LIVE de", UTILIZADOR, "- a enviar para", JOGO)
    await asyncio.to_thread(enviar_legenda)

@client.on(GiftEvent)
async def on_gift(event):
    nome = event.gift.name
    user = getattr(event.user, "nickname", None) or getattr(event.user, "unique_id", "?")
    # presentes em sequência (combo): só conta quando a sequência acaba
    if getattr(event.gift, "streakable", False) and getattr(event, "streaking", False):
        return
    qtd = getattr(event, "repeat_count", 1) or 1
    tipo = PRESENTES.get(nome)
    print("Presente: '%s' de %s x%d" % (nome, user, qtd))
    if tipo:
        await evento(tipo, user, qtd, nome)

@client.on(FollowEvent)
async def on_follow(event):
    await evento("follow", getattr(event.user, "nickname", "?"))

@client.on(ShareEvent)
async def on_share(event):
    await evento("share", getattr(event.user, "nickname", "?"))

@client.on(LikeEvent)
async def on_like(event):
    gostos["total"] += getattr(event, "count", 1) or 1
    while gostos["total"] >= GOSTOS_POR_EVENTO:
        gostos["total"] -= GOSTOS_POR_EVENTO
        await evento("like", getattr(event.user, "nickname", "?"))

@client.on(DisconnectEvent)
async def on_disconnect(event):
    print("Desligado da LIVE.")

if __name__ == "__main__":
    print("A ligar a", UTILIZADOR, "... (a LIVE tem de estar a decorrer)")
    client.run()
