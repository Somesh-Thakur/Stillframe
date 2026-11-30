# Getting past Windows SmartScreen

SmartScreen shows "Windows protected your PC" for programs it hasn't seen many downloads of. Two things make it go away: a **code-signing certificate** and **download reputation**. No option removes the warning on day one, but these do, from fastest and cheapest down.

## 1. winget (free, works now)

Programs installed with `winget install` don't get the SmartScreen prompt, because the download isn't marked as coming from the internet. Stillframe's winget package is in [`winget/`](winget). To publish a new version:

1. Run `build-installer.bat` and note the SHA256 it prints.
2. Upload `Stillframe-Setup.exe` to a GitHub release.
3. Copy the three files in `winget/manifests/.../<version>/` to a new version folder, and update `PackageVersion`, `InstallerUrl` and `InstallerSha256`.
4. Open a pull request to [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs) with that folder. Or run `wingetcreate update SomeshThakur.Stillframe --version <v> --urls <url> --submit`.

Microsoft checks each version automatically, usually within a few days.

## 2. Microsoft malware review (free, per file)

Send each new `Stillframe-Setup.exe` to <https://www.microsoft.com/wdsi/filesubmission>. Choose **Software developer** and **Incorrectly detected as malware/malicious**, and mention SmartScreen. It helps build reputation faster.

## 3. A code-signing certificate

Signing ties every download to one publisher, so reputation builds across releases instead of starting over each time.

| Option | Cost | Notes |
|---|---|---|
| [SignPath Foundation](https://signpath.org) | Free | For open-source projects. Requires a public repo, an OSI license, every shipped part open source (this includes the taskbar engine, `Ledge`), and an automated build on GitHub Actions. The certificate is issued to SignPath Foundation. |
| Certum Open Source Code Signing | About EUR 25 to 60 a year | Issued to individual open-source developers in most countries, including India. Uses the SimplySign cloud key, which works with `signtool`. |
| Any OV code-signing certificate | About USD 200 or more a year | From any trusted CA (Sectigo, DigiCert, SSL.com, and so on). |
| Azure Artifact Signing | About USD 10 a month | Individuals only in the USA and Canada for now. |

Once you have a certificate, signing is automatic:

```
set STILLFRAME_CERT_SHA1=<your certificate's thumbprint>
build-installer.bat
```

This signs `Stillframe.exe`, `StillframeWeb.exe`, the app window, the taskbar engine, the installer and the uninstaller. For a signer that doesn't use the certificate store, set `STILLFRAME_SIGN_CMD` to its full command instead (see the top of `build-installer.bat`).
