# Phase 4 — Policy Engine implementation notes

## Implemented in this source revision

- The Policy Center exposes each catalog entry's Windows default, recommendation metadata, current app-owned state, ADMX file/policy mapping, and conflict state.
- The native engine reads the referenced ADMX policy element from `%WINDIR%\\PolicyDefinitions` and resolves `displayName` / `explainText` against the user-language ADML file, falling back to `en-US`.
- The source inspector reports separate observations for the policy registry value under HKLM, its HKCU mirror, the PolicyManager current-device location, and the machine Group Policy State registry location. These are observations, not a fabricated single effective-policy verdict.
- Policy export/import serializes only BLACK//CORE-owned policy IDs and their applied/not-applied state. Import validates the file format, checksum and allowlisted IDs, creates a full safety backup first, and uses the existing transactional Apply/Revert engine. On partial failure it attempts to restore the safety backup.

## Explicit limitations

- The ADMX reader currently resolves the three policy definitions already present in the BLACK//CORE catalog; it is not a full general-purpose ADMX editor or a recursive catalog generator for every Windows policy.
- ADMX enabled/disabled XML fragments are exposed as source metadata; arbitrary ADMX element types are not converted into editable UI controls.
- Registry observations from HKLM/HKCU/PolicyManager/Group Policy State are not equivalent to a complete RSoP/MDM precedence calculation. The UI explicitly avoids claiming that registry presence alone is the effective policy.
- Policy import restores BLACK//CORE-owned applied states only. It does not overwrite domain GPO, MDM or manually configured external policy values.
