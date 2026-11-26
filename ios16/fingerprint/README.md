# Huella bajo pantalla · trabajo incompleto

Se conserva la serie experimental del panel y del controlador FPC. Los parches de iluminación, interrupciones y proveedor documentan etapas distintas del desarrollo. Varios se aplican sobre archivos intermedios de HakiOS y sirven como referencia para reconstruir la secuencia. El parche de hardware XNU recoge el punto de partida actual del sensor.

En `fod20`, `mitee_focd` abrió una sesión con el servicio del sensor y conectó con el puente Mesa. La interfaz quedó en la manzana mientras SpringBoard esperaba una respuesta de BiometricKit. `launchd` registró 33 caídas consecutivas de `biometrickitd` con `SIGSEGV`. Una ejecución aislada también reprodujo la caída. Al descargar el servicio Mesa, SpringBoard llegó a mostrar el teclado de código. El kernel aceptó el código y la interfaz volvió a detenerse después.

Quedó por localizar la causa del `SIGSEGV`, probar la estabilidad de SpringBoard y verificar el registro físico de una huella, el desbloqueo con una coincidencia autenticada y la persistencia tras reiniciar. Esta integración experimental se documenta como trabajo pendiente.
