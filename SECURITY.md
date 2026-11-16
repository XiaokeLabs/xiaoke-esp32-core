# Security Policy

[English](SECURITY.md) | [简体中文](SECURITY.zh-CN.md)

## Supported versions

Security fixes are applied on the default branch (`main`) of this repository.

## Reporting a vulnerability

Please **do not** open a public GitHub issue for security problems.

Instead, email security@xiaoke.click and include:

- Affected area (factory manager, OTA, boards, host tests, etc.)
- ESP-IDF / chip target if relevant
- Steps to reproduce and impact assessment

We will acknowledge receipt when possible and coordinate a fix and disclosure timeline.

## Scope notes

- This repository contains **factory firmware** only. Do not add game/app demos here.
- Do **not** commit API keys, object-storage credentials, `.env` files, or other
  secrets into this repository.
- SoftAP captive-portal pages and local Wi-Fi credentials handling should be
  reviewed carefully before shipping products.
