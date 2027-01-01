.. SPDX-License-Identifier: GPL-2.0

======================================
Dynamic Lighting LED class under Linux
======================================

:Date: November 2026
Author: Marco Scardovi <scardracs@disroot.org>
Author: Denis Benato <denis.benato@linux.dev>

Description
===========
The Dynamic Lighting LED class provides a vendor-agnostic sysfs interface for
complex, addressable illumination hardware such as per-key RGB keyboard
matrices, 2D LED matrix displays, addressable segment strips, and chassis
lightbars.

The class can either wrap a new LED class device or attach onto an LED that
the vendor driver already registered (including ``LED_MULTI_COLOR``).
``brightness`` stays the LED intensity. A driver may map it to a hardware
dimmer, and must not treat ``brightness`` 0 as clearing a persisted effect
or as the lighting-off switch: ``led_trigger_remove()`` sets brightness to
``LED_OFF``. Lighting off is ``enabled=false`` when ``set_enabled`` is
implemented. Multi-color programming is
``effects_palette``. Dynamic Lighting adds optional effect, speed, enable,
palette, and direct RGB attributes without requiring hidraw or a rewrite of
the existing LED registration.

See ``Documentation/ABI/testing/sysfs-class-leds-dynamic`` for the full
per-attribute ABI specification.

Design Rationale
================

Why not hardware-controlled LED triggers?
-----------------------------------------
The kernel's ``hw-controlled trigger`` interface hides or invalidates
``brightness`` while hardware control is active and removes trigger state on
brightness writes. A Dynamic Lighting effect is instead a persistent
controller state where ``brightness`` remains a readable/writable hardware
dimmer and lighting power is gated separately through ``enabled``.

Attribute creation and host attachment
--------------------------------------
Standalone registration uses ``led_classdev_init()`` and
``led_classdev_add()`` with a dedicated ``device_type``, matching multicolor
and flash LEDs. Attributes are created atomically when the device appears,
and driver-provided ``cdev->groups`` are preserved unchanged.

Host-attach (``ldev->host``) targets an already-registered LED whose
``dev->type`` may belong to another LED class (such as ``multicolor``), so
it cannot reuse ``dev->type``. It adds a single attribute group via
``device_add_group()``, minimizing the post-registration visibility window.

Directory Layout Example
========================
The following example uses ``<led>`` as a placeholder for a Dynamic Lighting
LED class device name. Optional attributes are omitted when the driver does
not implement the matching callback.

.. code-block:: console

    # ls -l /sys/class/leds/<led>/
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 brightness
    -r--r--r-- 1 root root 4096 Nov 12 17:00 max_brightness
    -r--r--r-- 1 root root 4096 Nov 12 17:00 zone_type
    -r--r--r-- 1 root root 4096 Nov 12 17:00 led_count
    -r--r--r-- 1 root root 4096 Nov 12 17:00 direct_sample_size
    -r--r--r-- 1 root root 4096 Nov 12 17:00 effect_index
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 effect
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 enabled
    -r--r--r-- 1 root root 4096 Nov 12 17:00 enabled_index
    -r--r--r-- 1 root root 4096 Nov 12 17:00 speed_range
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 speed
    -r--r--r-- 1 root root 4096 Nov 12 17:00 direction_index
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 direction
    -r--r--r-- 1 root root 4096 Nov 12 17:00 max_palette_entries
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 effects_palette
    -r--r--r-- 1 root root 4096 Nov 12 17:00 power_states_index
    -rw-r--r-- 1 root root 4096 Nov 12 17:00 power_states
    --w------- 1 root root  504 Nov 12 17:00 direct_buffer

Attaching to an existing LED
============================
Drivers that already expose a LED can publish Dynamic Lighting as extra
attributes on that same directory. Keep the existing color path, point
``host`` at the registered LED, and supply only the ops the hardware
already implements:

.. code-block:: c

    static const struct led_dynamic_ops my_ops = {
        .set_effect  = my_set_effect,
        .set_speed   = my_set_speed,
        .set_enabled = my_set_enabled,
    };

    ldev->host = existing_led_cdev;
    ldev->ops = &my_ops;
    ldev->effects = my_effects;
    ldev->num_effects = ARRAY_SIZE(my_effects);
    led_classdev_dynamic_register(NULL, ldev);

When ``host`` is set, ``parent`` and ``init_data`` must be NULL: the class
only adds attributes to the already-registered LED. Registration is
one-shot; unregister before registering the same ``ldev`` again. When
attached to a host LED, unregister the Dynamic Lighting extension before
unregistering the host.

``led_dynamic_fill_effects()`` can compact an existing capability bitmask
into a name table and fails if the selected names do not fit the destination
array. Effect names are defined by the driver; userspace must read
``effect_index``.

Locking Hierarchy & Invariants
==============================
To prevent kernel deadlocks between LED triggers, sysfs handlers, and bus
transfers, the subsystem enforces the following lock order:

Input parsing and checks that do not depend on locked state run before
acquiring either mutex. For operations that change state:

1. Acquire outer mutex: ``mutex_lock(&cdev->led_access)``.
2. Acquire internal mutex: ``mutex_lock(&ldev->lock)``, validate against
   locked state, dispatch the driver callback, and update state on success.
   If the callback fails, return without detaching any active LED trigger.
3. Release internal mutex: ``mutex_unlock(&ldev->lock)``.
4. If the operation replaced trigger-driven output and succeeded,
   disengage/remove the active LED trigger via ``led_trigger_remove(cdev)``
   (never called under ``ldev->lock``). This applies to ``effect``,
   ``enabled``, ``speed``, ``direction``, ``effects_palette``,
   ``power_states``, and validated completed ``direct_buffer`` writes.
5. Release outer mutex: ``mutex_unlock(&cdev->led_access)``.

Driver callbacks must not persist class-owned fields (``current_effect``,
``speed``, ``enabled``, ``palette``, ``active_power_states``) on failure; the core
writes those fields only after a successful callback. ``brightness_set_blocking``
is not called with ``ldev->lock`` held and must take it if it mutates the
same state. ``led_trigger_remove()`` calls that hook with ``LED_OFF``. The
driver must treat that as intensity, not as powering the zone off and not
as forgetting the selected effect. Zone power belongs to ``enabled``.

When Dynamic Lighting is attached to an existing LED, ``cdev`` in the lock
order is that host LED (``led_dynamic_cdev()``), not the unused embedded
``ldev->cdev``.

``direct_buffer`` writes that are not exactly
``led_count * direct_sample_size`` bytes, and that cannot be completed by later
``PAGE_SIZE`` chunks from offset 0 by the same open file, are rejected with
``-EINVAL``. (For zero-length writes, kernfs returns ``0`` in
``sysfs_kf_bin_write()`` before invoking the attribute callback.)
Because kernfs splits binary writes at ``PAGE_SIZE`` and does not expose
``atomic_write_len`` through sysfs, the class stages partial chunks internally
and calls ``direct_write()`` once the complete frame has arrived.

Examples
========

Selecting an effect and speed advertised by the device:
-------------------------------------------------------
.. code-block:: console

    # cat /sys/class/leds/<led>/effect_index
    # echo <effect> > /sys/class/leds/<led>/effect
    # echo 1 > /sys/class/leds/<led>/speed

Turning lighting off without changing the selected effect:
----------------------------------------------------------
.. code-block:: console

    # echo false > /sys/class/leds/<led>/enabled

Configuring a custom 3-color palette:
-------------------------------------
.. code-block:: console

    # echo "#ff0000 #00ff00 #0000ff" > /sys/class/leds/<led>/effects_palette

Enabling illumination during boot and awake states:
---------------------------------------------------
.. code-block:: console

    # echo "boot awake" > /sys/class/leds/<led>/power_states

Streaming a direct RGB frame (for a 168-LED device, 504 bytes):
----------------------------------------------------------------
.. code-block:: console

    # dd if=/dev/urandom of=/sys/class/leds/<led>/direct_buffer bs=504 count=1
