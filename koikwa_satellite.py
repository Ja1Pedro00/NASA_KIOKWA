import sys
import asyncio
import nest_asyncio
import re
import time
import requests
import pandas as pd
import matplotlib.pyplot as plt
from bleak import BleakScanner, BleakClient
from datetime import datetime
import keyboard

nest_asyncio.apply()
if sys.platform.startswith("win"):
    asyncio.set_event_loop_policy(asyncio.WindowsSelectorEventLoopPolicy())

NAME = "HeltecV3-BLE"
TX_UUID = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"
pat = re.compile(r"T=([-+0-9.]+),P=([-+0-9.]+),LAT=([-+0-9.]+),LON=([-+0-9.]+)")
ts, Ts, Ps, Lats, Lons = [], [], [], [], []

def on_notify(_, data: bytearray):
    s = data.decode("utf-8", errors="ignore").strip()
    m = pat.search(s)
    if m:
        Ts.append(float(m.group(1)))
        Ps.append(float(m.group(2)))
        Lats.append(float(m.group(3)))
        Lons.append(float(m.group(4)))
        ts.append(datetime.now())
    print(s)

async def wait_for_esc_or_a():
    """Aguarda até que a tecla ESC ou 'a' seja pressionada."""
    print("Pressione 'ESC' ou 'a' para encerrar a coleta e gerar os gráficos...")
    while True:
        if keyboard.is_pressed('esc') or keyboard.is_pressed('a'):
            break
        await asyncio.sleep(0.1)

async def main():
    print("Escaneando...")
    dev = await BleakScanner.find_device_by_filter(
        lambda d, ad: (ad.local_name or d.name) == NAME,
        timeout=20.0
    )
    if dev is None:
        print("Não encontrado. Dispositivos visíveis:")
        for d in await BleakScanner.discover(timeout=10.0):
            print(f"- {d.address}  {d.name}")
        raise SystemExit(1)
    print(f"Conectando a {dev.address} ({dev.name})...")
    async with BleakClient(dev) as client:
        try:
            await client.start_notify(TX_UUID, on_notify)
        except Exception:
            svcs = await client.get_services()
            started = False
            for s in svcs:
                for ch in s.characteristics:
                    if "notify" in ch.properties:
                        await client.start_notify(ch.uuid, on_notify)
                        started = True
                        break
                if started: break
            if not started:
                raise RuntimeError("Nenhuma characteristic com notify encontrada.")
        print("Recebendo dados... (Pressione 'ESC' ou 'a' para encerrar)")
        await wait_for_esc_or_a()  # Aguarda tecla para encerrar
        try: await client.stop_notify(TX_UUID)
        except: pass
    if ts:
        df = pd.DataFrame({"time": ts, "T": Ts, "P": Ps, "LAT": Lats, "LON": Lons})
        fig, axs = plt.subplots(4, 1, figsize=(11, 10), sharex=True)
        axs[0].plot(df["time"], df["T"]);   axs[0].set_ylabel("T [°C]")
        axs[1].plot(df["time"], df["P"]);   axs[1].set_ylabel("P [hPa]")
        axs[2].plot(df["time"], df["LAT"]); axs[2].set_ylabel("LAT")
        axs[3].plot(df["time"], df["LON"]); axs[3].set_ylabel("LON"); axs[3].set_xlabel("tempo")
        fig.tight_layout(); plt.gcf().autofmt_xdate(); plt.show()
        med = df[["T","P","LAT","LON"]].median(numeric_only=True)
        print(f"Medianas: T={med['T']:.2f} °C | P={med['P']:.2f} hPa | LAT={med['LAT']:.6f} | LON={med['LON']:.6f}")

        # --- Início: Comparação com NASA POWER ---
        def buscar_dados_nasa_power(lat, lon, start_year, end_year):
            params = {
                "parameters": "T2M,PS",  # Temperatura a 2m e pressão ao nível do mar (PS)
                "community": "AG",
                "longitude": lon,
                "latitude": lat,
                "start": start_year,
                "end": end_year,
                "format": "JSON"
            }
            response = requests.get(
                "https://power.larc.nasa.gov/api/temporal/climatology/point",
                params=params
            )
            return response.json()

        # Buscar dados da NASA POWER (usando 2020-2023 como exemplo)
        dados_nasa = buscar_dados_nasa_power(
            med["LAT"],
            med["LON"],
            "2020",
            "2023"
        )

        # Extrair valores esperados (média mensal para o mês atual)
        mes_atual = datetime.now().month
        meses = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"]
        mes_str = meses[mes_atual - 1]

        # Extrair temperatura e pressão (caminho correto)
        temp_esperada = dados_nasa["properties"]["parameter"]["T2M"][mes_str]
        pressao_esperada = dados_nasa["properties"]["parameter"]["PS"][mes_str] * 10  # Converter kPa para hPa

        # Preparar dados para comparação
        dados_comparacao = pd.DataFrame({
            "Fonte": ["Meus Dados (Mediana)", "NASA POWER"],
            "Temperatura (°C)": [med["T"], temp_esperada],
            "Pressão (hPa)": [med["P"], pressao_esperada]
        })

        # Plotar gráfico de barras
        fig, ax = plt.subplots(1, 2, figsize=(12, 5))
        ax[0].bar(dados_comparacao["Fonte"], dados_comparacao["Temperatura (°C)"], color=["blue", "orange"])
        ax[0].set_title("Comparação: Temperatura")
        ax[0].set_ylabel("Temperatura (°C)")
        ax[1].bar(dados_comparacao["Fonte"], dados_comparacao["Pressão (hPa)"], color=["blue", "orange"])
        ax[1].set_title("Comparação: Pressão Atmosférica")
        ax[1].set_ylabel("Pressão (hPa)")
        plt.suptitle(f"Comparação entre seus dados e NASA POWER\nLat: {med['LAT']:.6f}, Lon: {med['LON']:.6f}, Data: {datetime.now().strftime('%Y-%m-%d')}")
        plt.tight_layout()
        plt.show()

        # Exibir valores
        print("\nSeus dados vs NASA POWER:")
        print(dados_comparacao)
    else:
        print("Sem dados coletados.")

# Instalar a biblioteca keyboard se não estiver instalada
try:
    import keyboard
except ImportError:
    print("Instalando a biblioteca 'keyboard'...")
    import subprocess
    subprocess.check_call([sys.executable, "-m", "pip", "install", "keyboard"])
    import keyboard

asyncio.run(main())
