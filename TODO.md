# Hardware driver TODO

## STM32F4 SPI DMA

Keep the blocking io::ISpiDevice contract and the polling implementation.
Add DMA as an opt-in backend after measuring the crossover on target.

- Route DMA completion, error and abort interrupts to the owning task.
  Keep the ISR small and isolate FreeRTOS notification details in the adapter.
- Use one budget across segments and abort. Handle a late interrupt from a
  previous request without completing the new one.
- On timeout or error, stop requests and both streams, clear pending IRQs,
  finish or reset SPI and release CS before returning. Prove that DMA can
  no longer access caller buffers or descriptors after any return.
- Cover dummy bytes, discarded RX, in-place exchange, DMA-inaccessible RAM,
  transfer-count limits and one uninterrupted CS assertion across chunks.
- Test on hardware with forced errors, missing interrupts and concurrent
  task load. Compare throughput, CPU time, Flash, RAM and peak stack.
