<script setup lang="ts">
// The list of the ESP-NOW page, so that a new board has to be added in one place only
import { MAKERS } from '../../../custom_components/espnow2mqtt/frontend/boards.js'
</script>

<template>
  <table>
    <thead>
      <tr>
        <th>Board</th>
        <th>In deep sleep</th>
        <th>From</th>
      </tr>
    </thead>
    <tbody v-for="{ maker, boards } in MAKERS" :key="maker">
      <tr>
        <th colspan="3" scope="colgroup">{{ maker }}</th>
      </tr>
      <tr v-for="{ id, name, current, from, source, note } in boards" :key="id">
        <td>{{ name }}</td>
        <td>{{ current }} µA</td>
        <td>
          <a v-if="source" :href="source" target="_blank" rel="noreferrer">{{ from }}</a>
          <template v-else>{{ from }}</template
          ><template v-if="note">. {{ note }}</template>
        </td>
      </tr>
    </tbody>
  </table>
</template>
