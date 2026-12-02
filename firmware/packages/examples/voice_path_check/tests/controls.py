import time


def choose(console, action):
    console.send("panel 0 0")
    edge = console.wait(r"ui-panel: crc=\w+ pixels=\d+ edge=(\d+)")
    if int(edge[1]) != 160:
        console.send("tap 300 18")
        console.wait(r"ui-lcd: presented screen=0 bar=1 drawer=1")
        time.sleep(0.3)
    y = 22 + 44 * (action - 1)
    console.send(f"tap 225 {y}")
    console.wait(rf"ui-touch: release x=225 y={y} event={65536 + action}\b")
