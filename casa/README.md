# Build di casa

Ramo `casa-<versione>`: il tag ufficiale di UrBackup più le correzioni ancora non rilasciate
(ognuna ha anche un ramo `fix-*` da `dev` per la pull request verso `uroni/urbackup_backend`).

A ogni push il workflow `.github/workflows/casa.yml` costruisce il pacchetto `.deb` del server
(`casa/build-deb.sh`, come `build_server_debian.sh`) e l'immagine Docker (`casa/Dockerfile`,
uguale a `uroni/urbackup-server`), e la pubblica come
`ghcr.io/nicola-milani/urbackup-server:<ramo>-<commit>` per amd64 e arm64.

Correzioni incluse in `casa-2.5.38` (versione `2.5.38-casa5`):

- `fix-ldap-map-parsing`: più mappature LDAP separate da `/` (`ldap_group_rights_map`,
  `ldap_class_rights_map`).
- `fix-session-key-log`: il log non riporta più la chiave di sessione delle connessioni cifrate
  (`Encrypting with key …` nel log in diretta).
- `fix-ldap-username-field` (dal ramo `2.5.x`): campo utente visibile nel login se l'LDAP è attivo,
  anche con un solo utente locale.
- `fix-keep-session-on-reload` (dal ramo `2.5.x`): la sessione dell'interfaccia sopravvive al
  refresh della pagina (sessionStorage della scheda); menu utente in alto a destra con "Esci" (logout).
