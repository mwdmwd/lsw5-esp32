# MCU1 bootloader recovery

The optional [recovery package](packages/hmi-recovery.yaml) adds `/recovery` to the ESPHome web server. It talks to the 512 KiB GD32 HMI's second-stage bootloader at 115200 baud, 8N1, and works even with a blank application, as long as the bootloader runs when the HMI resets.

Prefer `/firmware` at 9600 baud if the HMI application works. The bootloader erases the entire 464 KiB application area before receiving data and has no rollback or CRC check. A pending image in external NOR flash can also overwrite the recovered application on the next boot.

## Enable

Include both packages in your logger YAML:

```yaml
packages:
  logger: !include lsw5-esp32.yaml
  recovery: !include packages/hmi-recovery.yaml
```

Alternatively, set `hmi_recovery: true` in `deye_firmware_upgrade`.

## Test run

1. Open `/recovery` and click **Arm test run** (no image needed). Wait for **Armed**.
2. Restart the HMI within 30 s by holding the physical **Back** key for 5 s until it resets, then release it. If the panel is unresponsive, reset or power-cycle the HMI externally.
3. The test run passes when the logger sees the erase prompt, sends `NO`, and returns to 9600 baud. It works even with a blank application.

## Restore

1. Stage a 1 KiB-aligned MCU1 Deye package (at most 464 KiB) on `/recovery` and compare the displayed SHA-256 with your local file.
2. Type `ERASE MCU1` and click **Arm restore**. Wait for **Armed**, then reset the HMI. **Disarm** remains available until the loader prompt is accepted.
3. Keep power stable while the image streams (no block retries). **Passed** means the bootloader reported success and the expected byte count, and the logger returned to 9600 baud. Check that the HMI boots and telemetry resumes.

If a failure leaves erase or reception ambiguous, Modbus polling stays paused (`Held`) so ordinary polls are not consumed as raw firmware bytes. Reset MCU1 out of the loader, then type `RESUME` on `/recovery` to release the UART.
