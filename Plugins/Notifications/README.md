# KIOT Plugin: Notifications

Creates a Home Assistant notify entity per computer and shows what it receives as a KDE notification.

## Message

A plain text message is shown as it is. A JSON object can set more; all fields but `message` are optional:

| Field | Description |
|---|---|
| `message` | The text of the notification |
| `title` | Optional: the title (default: `kiot`) |
| `urgency` | Optional: `low`, `normal`, `high` or `critical` (default: `normal`). A critical notification is shown even in Do Not Disturb mode and stays until it is dismissed |
| `url` | Optional: opened when the notification is clicked, e.g. a Home Assistant dashboard. Only `http`, `https` and `mailto` links; others are ignored |
| `tag` | Optional: a later message with the same tag replaces this notification instead of adding another one, and `"message": "clear_notification"` with the tag removes it, also from the history (as with the companion app's `tag` and `clear_notification`) |

Example, from a Home Assistant script or automation:

```yaml
action: notify.send_message
target:
  entity_id: notify.mycomputer_notifications
data:
  message: >-
    {{ {"title": "Washing machine", "message": "Done", "urgency": "high",
        "url": "https://homeassistant.local:8123/dashboard-home"} | to_json }}
```

A status that changes and is cleared once it's resolved:

```yaml
action: notify.send_message
target:
  entity_id: notify.mycomputer_notifications
data:
  message: >-
    {{ {"title": "Front door", "message": "Open for 10 minutes", "tag": "front-door"} | to_json }}
```

and later, with the same tag:

```yaml
  message: >-
    {{ {"message": "clear_notification", "tag": "front-door"} | to_json }}
```

kiot remembers tags while it runs: after a restart of kiot, a clear for a notification shown before is ignored.

## Notification settings

The notifications are kiot's own (`kiot.notifyrc`), so their sound, popup and history can be set in
System Settings → Notifications → Applications → Kiot.

In the Flatpak, notifications go through the notification portal: urgency and the click action work,
but the host's System Settings does not list kiot's notification events, and a clicked notification
may not stay in the history.
