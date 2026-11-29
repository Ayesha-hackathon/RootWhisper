import requests
import json

BASE = "http://127.0.0.1:8000/api/v1"

def run_sequence(plant_id, sm, ntc, amb, rh, lux):
    print(f"=== Testing Sequence for {plant_id} ===")
    # 1. Assign plant via dropdown API endpoint
    assign_res = requests.post(
        f"{BASE}/devices/ESP32_PORTABLE_01/assign",
        json={"plant_id": plant_id},
        timeout=5
    )
    assert assign_res.status_code == 200, f"Assign failed: {assign_res.text}"
    assign_data = assign_res.json()
    print(f"1. [API] POST /assign -> status={assign_data.get('status')}, assigned_plant_id={assign_data.get('assigned_plant_id')}")

    # 2. Get assignment (simulating ESP32 syncPlantAssignment)
    get_res = requests.get(f"{BASE}/devices/ESP32_PORTABLE_01/assignment", timeout=5)
    assert get_res.status_code == 200, f"Get assignment failed: {get_res.text}"
    assigned = get_res.json()["assigned_plant_id"]
    assert assigned == plant_id, f"Expected {plant_id}, got {assigned}"
    print(f"2. [ESP32 LOG] [SYNC] Assigned plant: {assigned}")

    # 3. ESP32 Telemetry POST with active plant
    payload = {
        "device_id": "ESP32_PORTABLE_01",
        "plant_id": assigned,
        "soil_moisture": sm,
        "ntc_adc": ntc,
        "ntc_baseline_adc": 620.0,
        "ntc_delta_adc": round(ntc - 620.0, 1),
        "thermal_trend": "STABLE",
        "ambient_temperature": amb,
        "humidity": rh,
        "light_intensity": lux,
        "is_simulated": False
    }
    print(f"3. [ESP32 LOG] [TELEMETRY] Sending readings for plant: {assigned}")
    print(f"   Payload: {json.dumps(payload)}")
    post_res = requests.post(f"{BASE}/telemetry", json=payload, timeout=5)
    assert post_res.status_code in [200, 201], f"Post failed: {post_res.text}"
    post_data = post_res.json()
    tid = post_data["telemetry_id"]
    print(f"   [ESP32 LOG] [HTTP] Telemetry accepted: {post_res.status_code} (telemetry_id: {tid})")
    assert post_data["plant_id"] == plant_id

    # 4. Plant-specific latest telemetry API check
    latest_res = requests.get(f"{BASE}/telemetry/{plant_id}/latest", timeout=5)
    assert latest_res.status_code == 200, f"Latest telemetry failed: {latest_res.text}"
    latest_data = latest_res.json()
    assert latest_data["telemetry"]["plant_id"] == plant_id
    assert latest_data["telemetry"]["soil_moisture_pct"] == sm
    print(f"4. [API] GET /telemetry/{plant_id}/latest -> id={latest_data['telemetry']['id']}, plant_id={latest_data['telemetry']['plant_id']}, soil_moisture={sm}%, temp={amb}C")
    print(f"=== Sequence {plant_id} SUCCESS ===\n")

if __name__ == "__main__":
    # Sequence A: Tulsi
    run_sequence("TULSI_01", 77.0, 520.0, 27.0, 50.0, 60.0)

    # Sequence B: Hibiscus
    run_sequence("HIBISCUS_01", 58.5, 605.0, 26.0, 55.0, 250.0)

    # Sequence C: Money Plant
    run_sequence("MONEYPLANT_01", 45.0, 630.0, 25.5, 62.0, 120.0)

    # Restore to TULSI_01
    requests.post(f"{BASE}/devices/ESP32_PORTABLE_01/assign", json={"plant_id": "TULSI_01"}, timeout=5)

    print(">>> ALL THREE DYNAMIC ASSIGNMENT SEQUENCES VERIFIED 100% SUCCESSFULLY! <<<")
